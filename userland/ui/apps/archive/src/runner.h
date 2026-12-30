/* runner: one tool run as a child of its own, started with its words as an
 * array (posix_spawn: no shell stands between, and nothing is looked for
 * along PATH). Its standard input is /dev/null; its standard error, and
 * its standard output unless that goes to a file, come back through pipes
 * that are read a little at a time, so the window that started it stays
 * alive while it runs. */
#ifndef RIO_ARCHIVE_RUNNER_H
#define RIO_ARCHIVE_RUNNER_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define RUNNER_KILLED 128 /* runner_code for a child ended by signal n is this plus n */

struct runner {
    pid_t pid;
    int out_fd, err_fd; /* what is read from; -1: shut */
    bool running;
    bool cancelled;     /* runner_cancel was asked */
    int status;         /* as waitpid gave it, once it ended */
};

/* Where what the child writes goes: each is given the bytes as they come. Either may be NULL. */
struct runner_sink {
    void (*out)(void *ctx, const char *bytes, size_t n);
    void (*err)(void *ctx, const char *bytes, size_t n);
    void *ctx;
};

/* Starts argv[0] with the words argv. `out_file` is -1 for the child's
 * standard output to come back through the sink, else a file it is written
 * to (the runner shuts its own hold on it, started or not). 0, or -1 with
 * errno: ENOENT when there is no such program. */
int runner_start(struct runner *r, char *const argv[], int out_file);

/* Waits up to `timeout_ms` for the child to say something or end, and
 * hands the sink what it said. True while the child runs; false once it
 * has ended and been waited for (and for a runner that never started). */
bool runner_step(struct runner *r, int timeout_ms, const struct runner_sink *sink);

/* Asks the running child to end (SIGTERM). Nothing it wrote is removed. It still has to be stepped to its end. */
void runner_cancel(struct runner *r);

/* The ended child's exit code, or RUNNER_KILLED plus the signal that ended it. */
int runner_code(const struct runner *r);

#endif
