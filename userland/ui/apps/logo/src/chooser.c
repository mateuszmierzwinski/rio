#define _GNU_SOURCE
#include "chooser.h"

#include <errno.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHOOSER "/usr/bin/rio-files"
#define ARGUMENTS 8

/* Everything the other end writes until it closes, into `text` with its end; how many bytes. */
static size_t read_to_the_end(int fd, char *text, size_t room) {
    size_t have = 0;
    while (have + 1u < room) {
        ssize_t got = read(fd, text + have, room - 1u - have);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            break;
        }
        have += (size_t)got;
    }
    text[have] = '\0';
    return have;
}

/* The chooser run with these arguments and waited for: its first line of output into `path`. False when that is no path. */
static bool run_the_chooser(char *const arguments[], char *path, size_t room) {
    int ends[2];
    pid_t child;
    if (pipe(ends) != 0) {
        return false;
    }
    child = fork();
    if (child == 0) {
        (void)dup2(ends[1], STDOUT_FILENO);
        close(ends[0]), close(ends[1]);
        execv(CHOOSER, arguments);
        _exit(127);
    }
    close(ends[1]);
    (void)read_to_the_end(child > 0 ? ends[0] : -1, path, room);
    close(ends[0]);
    if (child > 0) {
        (void)waitpid(child, NULL, 0);
    }
    path[strcspn(path, "\n")] = '\0';
    return path[0] == '/';
}

bool chooser_open(const char *folder, char *path, size_t room) {
    char *arguments[ARGUMENTS] = {CHOOSER, "-choose", "open", (char *)folder, NULL};
    return run_the_chooser(arguments, path, room);
}

bool chooser_save(const char *folder, const char *name, char *path, size_t room) {
    char *arguments[ARGUMENTS] = {CHOOSER, "-choose", "save", "-name", (char *)name, (char *)folder, NULL};
    return run_the_chooser(arguments, path, room);
}
