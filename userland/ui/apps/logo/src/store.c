#define _GNU_SOURCE
#include "store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

bool store_folder(const char *home, char *folder, size_t room) {
    char documents[STORE_PATH];
    struct stat st;
    if (home == NULL || home[0] != '/' || snprintf(documents, sizeof documents, "%s/Documents", home) >= (int)sizeof documents ||
        snprintf(folder, room, "%s/Logo", documents) >= (int)room) {
        return false;
    }
    (void)mkdir(documents, 0755);
    (void)mkdir(folder, 0755);
    return stat(folder, &st) == 0 && S_ISDIR(st.st_mode);
}

bool store_name_ok(const char *name) {
    size_t n = name != NULL ? strnlen(name, STORE_NAME_MAX + 1u) : 0;
    if (n == 0 || n > STORE_NAME_MAX || name[0] == '.') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (name[i] == '/' || (unsigned char)name[i] < 0x20u || name[i] == 0x7f) {
            return false;
        }
    }
    return true;
}

bool store_path_ok(const char *path) {
    const char *leaf = path != NULL ? strrchr(path, '/') : NULL;
    if (leaf == NULL || path[0] != '/' || strnlen(path, STORE_PATH) >= STORE_PATH) {
        return false;
    }
    return strstr(path, "/../") == NULL && store_name_ok(leaf + 1);
}

/* Whether the path ends in these letters, in any case. */
static bool ends_in(const char *path, const char *suffix) {
    size_t n = strlen(path), m = strlen(suffix);
    return n >= m && strcasecmp(path + n - m, suffix) == 0;
}

enum logo_style store_style_of(const char *path) {
    return path != NULL && ends_in(path, ".clogo") ? STYLE_C : STYLE_CLASSIC;
}

const char *store_suffix(enum logo_style style) {
    return style == STYLE_C ? ".clogo" : ".logo";
}

bool store_add_suffix(char *path, size_t room, const char *suffix) {
    size_t n = strlen(path), m = strlen(suffix);
    if (ends_in(path, suffix)) {
        return true;
    }
    if (n + m + 1u > room) {
        return false;
    }
    memcpy(path + n, suffix, m + 1u);
    return true;
}

/* Why an open for reading failed, as a result. */
static enum store_result why_not_opened(void) {
    return errno == ENOENT ? STORE_MISSING : errno == ELOOP ? STORE_NOT_PLAIN : STORE_FAILED;
}

/* Up to `room` bytes read, however many reads it takes; how many, or -1. */
static ssize_t read_all(int fd, char *text, size_t room) {
    size_t have = 0;
    while (have < room) {
        ssize_t got = read(fd, text + have, room - have);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            return -1;
        }
        if (got == 0) {
            break;
        }
        have += (size_t)got;
    }
    return (ssize_t)have;
}

enum store_result store_read(const char *path, char *text, size_t room, uint32_t *n) {
    int fd = room > 0 ? open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK) : -1;
    enum store_result r = STORE_OK;
    struct stat st;
    ssize_t got = -1;
    *n = 0;
    if (fd < 0) {
        return room > 0 ? why_not_opened() : STORE_FAILED;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        r = STORE_NOT_PLAIN;
    } else if (st.st_size > (off_t)LOGO_TEXT_MAX || (size_t)st.st_size >= room) {
        r = STORE_TOO_LARGE;
    } else if ((got = read_all(fd, text, room - 1u)) < 0) {
        r = STORE_FAILED;
    }
    close(fd);
    if (r == STORE_OK) {
        text[got] = '\0';
        *n = (uint32_t)got;
        r = got > (ssize_t)LOGO_TEXT_MAX ? STORE_TOO_LARGE : memchr(text, '\0', (size_t)got) != NULL ? STORE_NOT_TEXT : STORE_OK;
    }
    return r;
}

/* What stands under the name now: nothing or a plain file is fine (STORE_OK), with `*there` saying which. */
static enum store_result look_at(const char *path, bool *there) {
    struct stat st;
    *there = lstat(path, &st) == 0;
    if (!*there) {
        return errno == ENOENT ? STORE_OK : STORE_FAILED;
    }
    return S_ISLNK(st.st_mode) ? STORE_IS_LINK : S_ISREG(st.st_mode) ? STORE_OK : STORE_NOT_PLAIN;
}

/* The bytes in a new file beside the name, made sure of, then renamed to the name. */
static bool write_beside(const char *path, const void *bytes, size_t n) {
    char beside[STORE_PATH + 24u];
    int fd, failed;
    snprintf(beside, sizeof beside, "%s.new-%ld", path, (long)getpid());
    (void)unlink(beside);
    fd = open(beside, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd >= 0 && write(fd, bytes, n) == (ssize_t)n && fsync(fd) == 0 && close(fd) == 0 && rename(beside, path) == 0) {
        return true;
    }
    failed = errno;
    if (fd >= 0) {
        (void)unlink(beside);
    }
    errno = failed;
    return false;
}

enum store_result store_write(const char *path, const void *bytes, size_t n, bool replace) {
    bool there;
    enum store_result r = store_path_ok(path) ? look_at(path, &there) : STORE_BAD_NAME;
    if (r != STORE_OK) {
        return r;
    }
    if (there && !replace) {
        return STORE_EXISTS;
    }
    return write_beside(path, bytes, n) ? STORE_OK : STORE_FAILED;
}

const char *store_said(enum store_result r) {
    static const char *const said[STORE_RESULTS] = {
        [STORE_OK] = "",
        [STORE_MISSING] = "there is no such file",
        [STORE_NOT_PLAIN] = "it is not a file (a folder, a link or a device)",
        [STORE_TOO_LARGE] = "it is too long for a turtle program",
        [STORE_NOT_TEXT] = "it is not a text",
        [STORE_EXISTS] = "a file with this name is already there",
        [STORE_IS_LINK] = "the name is a link to another place, and I do not write through links",
        [STORE_BAD_NAME] = "a file cannot have that name",
        [STORE_FAILED] = "the system refused",
    };
    return r < STORE_RESULTS ? said[r] : "";
}
