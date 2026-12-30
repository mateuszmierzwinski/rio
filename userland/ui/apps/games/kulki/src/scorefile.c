#define _GNU_SOURCE
#include "scorefile.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DIGITS_MOST 9u

uint32_t scorefile_parse(const char *text, size_t length) {
    uint32_t score = 0;
    size_t digits = 0;
    while (digits < length && digits < DIGITS_MOST && text[digits] >= '0' && text[digits] <= '9') {
        score = score * 10u + (uint32_t)(text[digits] - '0');
        digits++;
    }
    if (digits == 0) {
        return 0;
    }
    if (digits == length || (digits + 1u == length && text[digits] == '\n')) {
        return score;
    }
    return 0;
}

size_t scorefile_format(uint32_t score, char *text) {
    int written = snprintf(text, SCOREFILE_TEXT, "%u\n", score > SCOREFILE_MOST ? SCOREFILE_MOST : score);
    return written > 0 ? (size_t)written : 0;
}

/* Whether a game's name is lower-case letters and digits only: nothing that could lead a path elsewhere. */
static bool plain_name(const char *game) {
    size_t i = 0;
    for (; game[i] != '\0'; i++) {
        bool letter = game[i] >= 'a' && game[i] <= 'z', digit = game[i] >= '0' && game[i] <= '9';
        if (!letter && !digit) {
            return false;
        }
    }
    return i != 0;
}

bool scorefile_path(const char *home, const char *game, char *path, size_t room) {
    int written = -1;
    if (room == 0) {
        return false;
    }
    if (home != NULL && home[0] == '/' && game != NULL && plain_name(game)) {
        written = snprintf(path, room, "%s/.config/rio/games/%s.score", home, game);
    }
    if (written < 0 || (size_t)written >= room) {
        path[0] = '\0';
        return false;
    }
    return true;
}

uint32_t scorefile_read(const char *path) {
    char text[SCOREFILE_TEXT + 1u];
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    ssize_t n;
    if (fd < 0) {
        return 0;
    }
    n = read(fd, text, sizeof text);
    close(fd);
    return n > 0 && (size_t)n <= SCOREFILE_TEXT ? scorefile_parse(text, (size_t)n) : 0;
}

/* Every directory above the file at `path` made, when it is not there. False when one could not be. */
static bool make_the_directories(const char *path) {
    char upto[SCOREFILE_PATH];
    size_t length = strlen(path);
    if (length >= sizeof upto) {
        return false;
    }
    memcpy(upto, path, length + 1u);
    for (size_t i = 1; i < length; i++) {
        if (upto[i] != '/') {
            continue;
        }
        upto[i] = '\0';
        if (mkdir(upto, 0700) != 0 && errno != EEXIST) {
            return false;
        }
        upto[i] = '/';
    }
    return true;
}

/* The text written to a new file at `path` and brought to the disk. False when any of it failed. */
static bool write_whole(const char *path, const char *text, size_t length) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    bool ok;
    if (fd < 0) {
        return false;
    }
    ok = write(fd, text, length) == (ssize_t)length && fsync(fd) == 0;
    return close(fd) == 0 && ok;
}

bool scorefile_write(const char *path, uint32_t score) {
    char text[SCOREFILE_TEXT], fresh[SCOREFILE_PATH + 8u];
    size_t length = scorefile_format(score, text);
    int named = snprintf(fresh, sizeof fresh, "%s.new", path);
    if (length == 0 || named < 0 || (size_t)named >= sizeof fresh || !make_the_directories(path)) {
        return false;
    }
    if (write_whole(fresh, text, length) && rename(fresh, path) == 0) {
        return true;
    }
    (void)unlink(fresh);
    return false;
}
