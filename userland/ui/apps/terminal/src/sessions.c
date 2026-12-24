#define _GNU_SOURCE
#include "sessions.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define READS_A_PUMP 8 /* a busy program does not starve the window */

static struct session all[SESSIONS];
static uint32_t opened; /* how many were ever opened: a new one's number */
static pid_t departed[SESSIONS]; /* programs told to hang up and not yet gone: 0 is a free place */

struct session *session_at(uint32_t i) {
    return i < SESSIONS ? &all[i] : NULL;
}

uint32_t sessions_count(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SESSIONS; i++) {
        n += all[i].used ? 1u : 0u;
    }
    return n;
}

int32_t session_beside(uint32_t from, int32_t step) {
    const int32_t n = (int32_t)SESSIONS;
    for (int32_t k = 1; k < n; k++) {
        int32_t i = (((int32_t)from + k * step) % n + n) % n;
        if (all[i].used) {
            return i;
        }
    }
    return SESSION_NONE;
}

/* The child: its own session on the pty's other end, then the program. */
static void become(const char *slave, char *const *command) {
    int s;
    (void)setsid();
    s = open(slave, O_RDWR);
    if (s < 0) {
        _exit(126);
    }
    (void)ioctl(s, TIOCSCTTY, 0);
    (void)dup2(s, 0), (void)dup2(s, 1), (void)dup2(s, 2);
    if (s > 2) {
        close(s);
    }
    (void)setenv("TERM", "xterm", 1);
    if (chdir(getenv("HOME") != NULL ? getenv("HOME") : "/root") != 0) {
        (void)chdir("/");
    }
    execv(command[0], command);
    _exit(127);
}

/* A pty with `command` started on its other end: the master, not blocking
 * and closed in programs this one starts, with the child in *child; -1
 * without one. */
static int start(char *const *command, int32_t cols, int32_t rows, pid_t *child) {
    struct winsize size = {(unsigned short)rows, (unsigned short)cols, 0, 0};
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    const char *slave = NULL;
    if (master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0) {
        slave = ptsname(master);
    }
    if (slave != NULL) {
        (void)ioctl(master, TIOCSWINSZ, &size);
        *child = fork();
        if (*child == 0) {
            become(slave, command);
        }
    }
    if (slave == NULL || *child <= 0 || fcntl(master, F_SETFL, O_NONBLOCK) != 0) {
        if (master >= 0) {
            close(master);
        }
        return -1;
    }
    return master;
}

int32_t session_open(char *const *command, int32_t cols, int32_t rows) {
    struct session *s = NULL;
    pid_t child = 0;
    int master;
    for (uint32_t i = 0; i < SESSIONS && s == NULL; i++) {
        s = all[i].used ? NULL : &all[i];
    }
    master = s != NULL ? start(command, cols, rows, &child) : -1;
    if (master < 0) {
        return SESSION_NONE;
    }
    *s = (struct session){.used = true, .master = master, .child = child};
    snprintf(s->name, sizeof s->name, "Shell %u", ++opened);
    vt_init(&s->vt, cols, rows);
    return (int32_t)(s - all);
}

void session_close(uint32_t i) {
    struct session *s = session_at(i);
    if (s == NULL || !s->used) {
        return;
    }
    sessions_reap(); /* this place's last program, if it is gone by now */
    if (s->child > 0) {
        (void)kill(s->child, SIGHUP);
        departed[i] = s->child; /* it ends in its own time: sessions_reap takes it then */
    }
    close(s->master);
    s->used = false;
}

void sessions_reap(void) {
    for (uint32_t i = 0; i < SESSIONS; i++) {
        if (departed[i] > 0 && waitpid(departed[i], NULL, WNOHANG) != 0) {
            departed[i] = 0; /* gone, or never ours to wait for */
        }
    }
}

/* One read of the pty onto the screen: the bytes, 0 when there are none
 * now, -1 when the other end is gone. */
static int take(struct session *s) {
    uint8_t buf[4096];
    char answer[VT_REPLY_MAX];
    ssize_t n = read(s->master, buf, sizeof buf);
    uint32_t back;
    if (n <= 0) {
        return n < 0 && (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    }
    vt_feed(&s->vt, buf, (uint32_t)n);
    back = vt_take_reply(&s->vt, answer, sizeof answer);
    if (back != 0 && write(s->master, answer, back) < 0) {
        return -1;
    }
    return (int)n;
}

int session_pump(uint32_t i) {
    struct session *s = session_at(i);
    int total = 0;
    if (s == NULL || !s->used) {
        return -1;
    }
    for (int k = 0; k < READS_A_PUMP; k++) {
        int n = take(s);
        if (n <= 0) {
            total = n < 0 && total == 0 ? -1 : total;
            break;
        }
        total += n;
    }
    if (s->child == 0) {
        return total > 0 ? total : -1;
    }
    if (total >= 0 && waitpid(s->child, NULL, WNOHANG) == s->child) {
        s->child = 0;
        return total > 0 ? total : -1; /* what it wrote last is shown before it goes */
    }
    return total;
}

void session_write(uint32_t i, const char *bytes, uint32_t n) {
    const struct session *s = session_at(i);
    if (s != NULL && s->used && n != 0 && write(s->master, bytes, n) < 0) {
        perror("rio-terminal: write");
    }
}

void sessions_resize(int32_t cols, int32_t rows) {
    for (uint32_t i = 0; i < SESSIONS; i++) {
        struct winsize size;
        if (!all[i].used) {
            continue;
        }
        vt_resize(&all[i].vt, cols, rows);
        size = (struct winsize){(unsigned short)all[i].vt.rows, (unsigned short)all[i].vt.cols, 0, 0};
        (void)ioctl(all[i].master, TIOCSWINSZ, &size);
    }
}
