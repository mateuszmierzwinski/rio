#include "print.h"

#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

/* The tool started with its words going into the pipe: its process, or -1. */
static pid_t start(const char *tool, const char *path, int pipe_to) {
    char *const argv[] = {(char *)tool, (char *)path, NULL};
    posix_spawn_file_actions_t actions;
    pid_t child = -1;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        return -1;
    }
    posix_spawn_file_actions_adddup2(&actions, pipe_to, STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, pipe_to, STDERR_FILENO);
    if (posix_spawn(&child, tool, &actions, NULL, argv, environ) != 0) {
        child = -1;
    }
    posix_spawn_file_actions_destroy(&actions);
    return child;
}

/* The first line the tool said, without its end. */
static void read_a_line(int from, char *said) {
    ssize_t got = read(from, said, PRINT_SAID - 1u);
    said[got > 0 ? got : 0] = '\0';
    said[strcspn(said, "\r\n")] = '\0';
}

bool print_file(const char *tool, const char *path, char *said) {
    int ends[2], status = -1;
    pid_t child;
    if (pipe(ends) != 0) {
        snprintf(said, PRINT_SAID, "Printing could not be started.");
        return false;
    }
    child = start(tool, path, ends[1]);
    close(ends[1]);
    if (child < 0) {
        close(ends[0]);
        snprintf(said, PRINT_SAID, "The print tool is not installed.");
        return false;
    }
    read_a_line(ends[0], said);
    close(ends[0]);
    (void)waitpid(child, &status, 0);
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        snprintf(said, PRINT_SAID, "Sent to the printer.");
        return true;
    }
    if (said[0] == '\0') {
        snprintf(said, PRINT_SAID, "Printing failed.");
    }
    return false;
}
