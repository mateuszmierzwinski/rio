#define _GNU_SOURCE
#include "store.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* Up to `room` bytes of the file read, however they come; how many, or -1. */
static ssize_t read_it_all(int fd, char *bytes, size_t room) {
    size_t got = 0;
    while (got < room) {
        ssize_t more = read(fd, bytes + got, room - got);
        if (more < 0) {
            return -1;
        }
        if (more == 0) {
            break;
        }
        got += (size_t)more;
    }
    return (ssize_t)got;
}

char *store_read(const char *path, size_t most, size_t *n) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat st;
    char *bytes = NULL;
    ssize_t got = -1;
    *n = 0;
    if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= most) {
        bytes = malloc((size_t)st.st_size + 1u);
        got = bytes != NULL ? read_it_all(fd, bytes, (size_t)st.st_size) : -1;
    }
    if (fd >= 0) {
        close(fd);
    }
    if (got < 0) {
        free(bytes);
        return NULL;
    }
    bytes[got] = '\0';
    *n = (size_t)got;
    return bytes;
}

/* Every folder on the way to the file made, where it is not there. */
static void make_the_folders(const char *path) {
    char folder[PLAYLIST_PATH];
    if (snprintf(folder, sizeof folder, "%s", path) >= (int)sizeof folder) {
        return;
    }
    for (char *slash = strchr(folder + 1, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        (void)mkdir(folder, 0755);
        *slash = '/';
    }
}

/* All `n` bytes written and on the disk; false when not. */
static bool write_it_all(int fd, const char *bytes, size_t n) {
    while (n > 0) {
        ssize_t done = write(fd, bytes, n);
        if (done <= 0) {
            return false;
        }
        bytes += done, n -= (size_t)done;
    }
    return fsync(fd) == 0;
}

bool store_write(const char *path, const char *bytes, size_t n) {
    char beside[PLAYLIST_PATH + 32u];
    int fd;
    bool written;
    if (path[0] == '\0' || snprintf(beside, sizeof beside, "%s.new-%d", path, (int)getpid()) >= (int)sizeof beside) {
        return false;
    }
    make_the_folders(path);
    (void)unlink(beside);
    fd = open(beside, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        return false;
    }
    written = write_it_all(fd, bytes, n);
    written = close(fd) == 0 && written && rename(beside, path) == 0;
    if (!written) {
        (void)unlink(beside);
    }
    return written;
}

/* $HOME/.config/rio/music.conf; false without a home, or with one too long. */
static bool conf_path(char path[PLAYLIST_PATH]) {
    const char *home = getenv("HOME");
    return home != NULL && home[0] == '/' && snprintf(path, PLAYLIST_PATH, "%s/.config/rio/music.conf", home) < (int)PLAYLIST_PATH;
}

void store_load_conf(struct conf *c) {
    char path[PLAYLIST_PATH];
    size_t n = 0;
    char *text = conf_path(path) ? store_read(path, STORE_CONF_MOST, &n) : NULL;
    conf_parse(c, text, n);
    free(text);
}

bool store_save_conf(const struct conf *c) {
    char path[PLAYLIST_PATH], text[CONF_TEXT];
    size_t n = conf_format(c, text, sizeof text);
    return n < sizeof text && conf_path(path) && store_write(path, text, n);
}

/* The folder a file is in, for the relative paths of a playlist kept there. */
static void folder_of(const char *path, char folder[PLAYLIST_PATH]) {
    char *slash;
    snprintf(folder, PLAYLIST_PATH, "%s", path);
    slash = strrchr(folder, '/');
    if (slash == NULL) {
        folder[0] = '\0';
    } else {
        slash[slash == folder ? 1 : 0] = '\0';
    }
}

uint32_t store_load_playlist(struct playlist *p, const char *path) {
    char folder[PLAYLIST_PATH];
    size_t n = 0;
    char *text = store_read(path, STORE_PLAYLIST_MOST, &n);
    uint32_t added;
    folder_of(path, folder);
    added = text != NULL ? playlist_parse_m3u(p, text, n, strcmp(folder, "/") == 0 ? "" : folder) : 0;
    free(text);
    return added;
}

bool store_save_playlist(const struct playlist *p, const char *path) {
    size_t n = playlist_write_m3u(p, NULL, 0);
    char *text = malloc(n + 1u);
    bool saved = text != NULL && playlist_write_m3u(p, text, n + 1u) == n && store_write(path, text, n);
    free(text);
    return saved;
}

bool store_is_playlist(const char *path) {
    const char *dot = strrchr(path, '.');
    return dot != NULL && (strcasecmp(dot, ".m3u") == 0 || strcasecmp(dot, ".m3u8") == 0);
}
