#define _GNU_SOURCE
#include "chooser.h"

#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHOOSER "/usr/bin/rio-files"

/* The chooser run with these arguments, its output's first line into `path`; true for an absolute path. */
static bool ask(char *const arguments[], char *path, size_t room) {
    int ends[2];
    pid_t child;
    ssize_t n;
    if (room == 0 || pipe(ends) != 0) {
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
    n = child > 0 ? read(ends[0], path, room - 1u) : 0;
    close(ends[0]);
    if (child > 0) {
        (void)waitpid(child, NULL, 0);
    }
    path[n > 0 ? n : 0] = '\0';
    path[strcspn(path, "\n")] = '\0';
    return path[0] == '/';
}

bool chooser_open(const char *folder, char *path, size_t room) {
    char *arguments[] = {CHOOSER, "-choose", "open", (char *)folder, NULL};
    return ask(arguments, path, room);
}

bool chooser_save(const char *folder, const char *name, char *path, size_t room) {
    char *arguments[] = {CHOOSER, "-choose", "save", "-name", (char *)name, (char *)folder, NULL};
    return ask(arguments, path, room);
}
