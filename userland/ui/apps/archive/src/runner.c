#define _GNU_SOURCE
#include "runner.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHUNK 4096
#define CHUNKS_A_STEP 16 /* so a talkative child cannot hold the window for long */

extern char **environ;

static void shut(int *fd) {
    if (*fd >= 0) {
        close(*fd);
    }
    *fd = -1;
}

/* The child started with its three standard files put in place; posix_spawn's error number, 0 when it started. */
static int spawn(struct runner *r, char *const argv[], int out, int err) {
    posix_spawn_file_actions_t actions;
    int failed = posix_spawn_file_actions_init(&actions);
    if (failed != 0) {
        return failed;
    }
    failed = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    failed = failed != 0 ? failed : posix_spawn_file_actions_adddup2(&actions, out, STDOUT_FILENO);
    failed = failed != 0 ? failed : posix_spawn_file_actions_adddup2(&actions, err, STDERR_FILENO);
    failed = failed != 0 ? failed : posix_spawn(&r->pid, argv[0], &actions, NULL, argv, environ);
    (void)posix_spawn_file_actions_destroy(&actions);
    return failed;
}

int runner_start(struct runner *r, char *const argv[], int out_file) {
    int out[2] = {-1, -1}, err[2] = {-1, -1}, failed;
    *r = (struct runner){.pid = -1, .out_fd = -1, .err_fd = -1};
    if (pipe2(err, O_CLOEXEC) != 0 || (out_file < 0 && pipe2(out, O_CLOEXEC) != 0)) {
        failed = errno;
    } else {
        failed = spawn(r, argv, out_file >= 0 ? out_file : out[1], err[1]);
    }
    shut(&out[1]), shut(&err[1]);
    if (out_file >= 0) {
        close(out_file);
    }
    if (failed != 0) {
        shut(&out[0]), shut(&err[0]);
        errno = failed;
        return -1;
    }
    r->out_fd = out[0], r->err_fd = err[0], r->running = true;
    return 0;
}

/* What waits in one pipe read and handed on, a bounded amount of it; the pipe is shut at its end. */
static void drain(int *fd, short events, void (*take)(void *, const char *, size_t), void *ctx) {
    char bytes[CHUNK];
    struct pollfd more = {*fd, POLLIN, 0};
    if (*fd < 0 || (events & (POLLIN | POLLHUP | POLLERR)) == 0) {
        return;
    }
    for (int i = 0; i < CHUNKS_A_STEP; i++) {
        ssize_t got = read(*fd, bytes, sizeof bytes);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            shut(fd);
            return;
        }
        if (take != NULL) {
            take(ctx, bytes, (size_t)got);
        }
        if (poll(&more, 1, 0) <= 0) {
            return;
        }
    }
}

/* Both pipes are shut: the child is waited for, up to the time given. False once it has ended. */
static bool reap(struct runner *r, int timeout_ms) {
    pid_t ended = waitpid(r->pid, &r->status, WNOHANG);
    if (ended == 0) {
        (void)poll(NULL, 0, timeout_ms > 0 ? timeout_ms : 1);
        ended = waitpid(r->pid, &r->status, WNOHANG);
    }
    if (ended == 0 || (ended < 0 && errno == EINTR)) {
        return true;
    }
    r->running = false;
    return false;
}

bool runner_step(struct runner *r, int timeout_ms, const struct runner_sink *sink) {
    struct pollfd fds[2] = {{r->out_fd, POLLIN, 0}, {r->err_fd, POLLIN, 0}};
    if (!r->running) {
        return false;
    }
    if (r->out_fd < 0 && r->err_fd < 0) {
        return reap(r, timeout_ms);
    }
    if (poll(fds, 2, timeout_ms) > 0) {
        drain(&r->out_fd, fds[0].revents, sink != NULL ? sink->out : NULL, sink != NULL ? sink->ctx : NULL);
        drain(&r->err_fd, fds[1].revents, sink != NULL ? sink->err : NULL, sink != NULL ? sink->ctx : NULL);
    }
    return true;
}

void runner_cancel(struct runner *r) {
    if (r->running && r->pid > 0) {
        r->cancelled = true;
        (void)kill(r->pid, SIGTERM);
    }
}

int runner_code(const struct runner *r) {
    if (WIFEXITED(r->status)) {
        return WEXITSTATUS(r->status);
    }
    return RUNNER_KILLED + (WIFSIGNALED(r->status) ? WTERMSIG(r->status) : 0);
}
