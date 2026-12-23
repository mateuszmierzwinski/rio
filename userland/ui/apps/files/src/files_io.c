#define _GNU_SOURCE
#include "files_io.h"

#include <dirent.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

static void take(int dir, const struct dirent *d, struct files_list *out) {
    struct files_entry *e = &out->e[out->n];
    struct stat st;
    if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0) {
        return;
    }
    if (out->n == FILES_MAX || strlen(d->d_name) >= FILES_NAME) {
        out->more++;
        return;
    }
    memcpy(e->name, d->d_name, strlen(d->d_name) + 1u);
    e->dir = false, e->bytes = 0;
    if (fstatat(dir, d->d_name, &st, 0) == 0 || fstatat(dir, d->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0) {
        e->dir = S_ISDIR(st.st_mode);
        e->bytes = S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0u;
    }
    out->n++;
}

int files_read(const char *path, struct files_list *out) {
    DIR *dir = opendir(path);
    const struct dirent *d;
    out->n = 0, out->more = 0;
    if (dir == NULL) {
        return -1;
    }
    while ((d = readdir(dir)) != NULL) {
        take(dirfd(dir), d, out);
    }
    closedir(dir);
    return 0;
}
