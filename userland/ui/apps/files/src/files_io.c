#define _GNU_SOURCE
#include "files_io.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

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

int files_make_folder(const char *dir, const char *name) {
    char path[FILES_PATH];
    if (!files_join(dir, name, path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return mkdir(path, 0755);
}

int files_make_file(const char *dir, const char *name) {
    char path[FILES_PATH];
    int fd = files_join(dir, name, path) ? open(path, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0644) : -1;
    if (fd < 0) {
        errno = path[0] == '\0' ? ENAMETOOLONG : errno;
        return -1;
    }
    return close(fd);
}

#define COPY_DEPTH 32 /* folders inside folders: deeper than this is refused, not followed */

/* One file's bytes to a new file `to`, which must not be there. */
static int copy_file(const char *from, const char *to, mode_t mode) {
    static char piece[65536];
    int in = open(from, O_RDONLY | O_CLOEXEC), out = in >= 0 ? open(to, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, mode & 0777) : -1;
    ssize_t n = 0;
    int failed = out < 0 ? errno : 0;
    while (failed == 0 && (n = read(in, piece, sizeof piece)) > 0) {
        failed = write(out, piece, (size_t)n) == n ? 0 : (errno != 0 ? errno : EIO);
    }
    failed = failed == 0 && n < 0 ? errno : failed;
    if (out >= 0 && close(out) != 0 && failed == 0) {
        failed = errno;
    }
    if (in >= 0) {
        close(in);
    }
    errno = failed;
    return failed == 0 ? 0 : -1;
}

static int copy_tree(const char *from, const char *to, int depth);

/* Everything in folder `from` copied into the new folder `to`. */
static int copy_folder(const char *from, const char *to, mode_t mode, int depth) {
    char a[FILES_PATH], b[FILES_PATH];
    DIR *dir = depth < COPY_DEPTH && mkdir(to, (mode & 0777) | 0700) == 0 ? opendir(from) : NULL;
    const struct dirent *d;
    int rc = dir != NULL ? 0 : -1;
    if (dir == NULL && depth >= COPY_DEPTH) {
        errno = ELOOP;
    }
    while (rc == 0 && (d = readdir(dir)) != NULL) {
        if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0) {
            continue;
        }
        rc = files_join(from, d->d_name, a) && files_join(to, d->d_name, b) ? copy_tree(a, b, depth + 1) : -1;
    }
    if (dir != NULL) {
        int kept = errno;
        closedir(dir);
        errno = kept;
    }
    return rc;
}

/* A file or a folder; anything else (a device, a link) is passed over. */
static int copy_tree(const char *from, const char *to, int depth) {
    struct stat st;
    if (lstat(from, &st) != 0) {
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        return copy_folder(from, to, st.st_mode, depth);
    }
    return S_ISREG(st.st_mode) ? copy_file(from, to, st.st_mode) : 0;
}

/* Whether `dir` is `from` or lies inside it: a folder is not copied into itself. */
static bool inside(const char *from, const char *dir) {
    size_t n = strlen(from);
    return strncmp(from, dir, n) == 0 && (dir[n] == '\0' || dir[n] == '/');
}

int files_copy_into(const char *from, const char *dir, char *made) {
    char to[FILES_PATH];
    struct stat st;
    if (inside(from, dir)) {
        errno = EINVAL;
        return -1;
    }
    for (uint32_t attempt = 0; attempt < 100u; attempt++) {
        files_free_name(files_leaf(from), attempt, made);
        if (!files_join(dir, made, to)) {
            errno = ENAMETOOLONG;
            return -1;
        }
        if (lstat(to, &st) != 0) {
            return copy_tree(from, to, 0);
        }
    }
    errno = EEXIST;
    return -1;
}

/* The filesystem `path` is on, from /proc/mounts: the longest mount point that leads to it. */
static void filesystem_of(const char *path, struct files_details *out) {
    char line[256], at[64], kind[16];
    FILE *f = fopen("/proc/mounts", "r");
    size_t best = 0;
    while (f != NULL && fgets(line, sizeof line, f) != NULL) {
        size_t n;
        if (sscanf(line, "%*s %63s %15s", at, kind) != 2) {
            continue;
        }
        n = strlen(at);
        if (n >= best && strncmp(path, at, n) == 0 && (n == 1 || path[n] == '/' || path[n] == '\0')) {
            best = n;
            snprintf(out->filesystem, sizeof out->filesystem, "%s", kind);
            snprintf(out->mounted_at, sizeof out->mounted_at, "%s", at);
        }
    }
    if (f != NULL) {
        fclose(f);
    }
}

int files_details_of(const char *path, struct files_details *out) {
    struct stat st;
    struct statvfs v;
    memset(out, 0, sizeof *out);
    if (stat(path, &st) != 0 && lstat(path, &st) != 0) {
        return -1;
    }
    out->dir = S_ISDIR(st.st_mode);
    out->bytes = S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0u;
    out->on_disk = (uint64_t)st.st_blocks * 512u;
    out->modified = (long long)st.st_mtime;
    out->mode = (uint32_t)st.st_mode & 0777u;
    if (statvfs(path, &v) == 0) {
        out->disk_bytes = (uint64_t)v.f_blocks * v.f_frsize;
        out->disk_free = (uint64_t)v.f_bavail * v.f_frsize;
    }
    filesystem_of(path, out);
    return 0;
}

enum filekind files_io_kind(const char *path) {
    uint8_t first[FILEKIND_PEEK];
    ssize_t got = -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK); /* a pipe on the desktop is not waited on */
    if (fd >= 0) {
        got = read(fd, first, sizeof first);
        (void)close(fd);
    }
    return got >= 0 ? filekind_of(first, (size_t)got) : FILEKIND_UNKNOWN;
}
