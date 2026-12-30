#define _GNU_SOURCE
#include "place.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "outname.h"
#include "plan.h"

bool place_head(const char *path, uint8_t *head, size_t room, size_t *have, uint64_t *size) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    struct stat st;
    ssize_t got = -1;
    if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        got = read(fd, head, room);
    }
    if (fd >= 0) {
        close(fd);
    }
    if (got < 0) {
        return false;
    }
    *have = (size_t)got, *size = (uint64_t)st.st_size;
    return true;
}

uint64_t place_free_bytes(const char *folder) {
    struct statvfs fs;
    if (statvfs(folder, &fs) != 0 || fs.f_frsize == 0) {
        return UINT64_MAX;
    }
    return (uint64_t)fs.f_bavail > UINT64_MAX / fs.f_frsize ? UINT64_MAX : (uint64_t)fs.f_bavail * fs.f_frsize;
}

bool place_is_folder(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool is_taken(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 || errno != ENOENT;
}

bool place_new_folder(const char *folder, const char *stem, char *out, size_t room) {
    for (uint32_t number = 1; number <= OUT_NUMBER_MAX; number++) {
        if (!out_numbered(folder, stem, "", number, out, room)) {
            return false;
        }
        if (mkdir(out, 0755) == 0) {
            return true;
        }
        if (errno != EEXIST) {
            return false;
        }
    }
    return false;
}

int place_new_file(const char *folder, const char *name, char *out, size_t room) {
    char stem[OUT_NAME_MAX], suffix[OUT_NAME_MAX];
    if (!out_part(name, stem, sizeof stem, suffix, sizeof suffix)) {
        return -1;
    }
    for (uint32_t number = 1; number <= OUT_NUMBER_MAX; number++) {
        int fd;
        if (!out_numbered(folder, stem, suffix, number, out, room)) {
            return -1;
        }
        fd = open(out, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd >= 0 || errno != EEXIST) {
            return fd;
        }
    }
    return -1;
}

bool place_free_path(const char *folder, const char *stem, const char *suffix, char *out, size_t room) {
    for (uint32_t number = 1; number <= OUT_NUMBER_MAX; number++) {
        if (!out_numbered(folder, stem, suffix, number, out, room)) {
            return false;
        }
        if (!is_taken(out)) {
            return true;
        }
    }
    return false;
}

uint32_t place_taken(const struct entries *list, const char *folder, const char *const *only, size_t onlys) {
    char path[OUT_PATH_MAX + ENTRY_NAME_MAX];
    struct stat st;
    uint32_t taken = 0;
    for (uint32_t i = 0; i < list->n; i++) {
        const char *name = entries_name(list, i);
        if (list->e[i].type == ENTRY_DIR || !plan_wants(name, only, onlys)) {
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", folder, name);
        taken += lstat(path, &st) == 0 ? 1u : 0u;
    }
    return taken;
}
