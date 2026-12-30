#define _GNU_SOURCE
#include "file.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "names.h"
#include "utf8.h"

/* Up to `room` bytes read from the start of an open file; -1 when a read failed. */
static ssize_t read_up_to(int fd, char *bytes, size_t room) {
    size_t have = 0;
    while (have < room) {
        ssize_t got = read(fd, bytes + have, room - have);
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

/* A regular file opened for reading: its descriptor, or -1 with `*why` saying which refusal it is. */
static int open_plain(const char *path, enum file_result *why) {
    struct stat st = {0};
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        *why = errno == ENOENT ? FILE_MISSING : errno == EISDIR ? FILE_NOT_PLAIN : FILE_FAILED;
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (off_t)FILE_BYTES_MAX) {
        *why = !S_ISREG(st.st_mode) ? FILE_NOT_PLAIN : FILE_TOO_LARGE;
        close(fd);
        return -1;
    }
    return fd;
}

/* What `n` bytes read from a file are refused for, or FILE_OK for text. */
static enum file_result judge(const char *bytes, size_t n) {
    if (n > FILE_BYTES_MAX) {
        return FILE_TOO_LARGE;
    }
    if (utf8_has_nul(bytes, n)) {
        return FILE_BINARY;
    }
    return utf8_valid(bytes, n) ? FILE_OK : FILE_NOT_UTF8;
}

enum file_result file_read(const char *path, struct file_text *out) {
    enum file_result result = FILE_FAILED;
    int fd = open_plain(path, &result);
    char *bytes = fd >= 0 ? malloc((size_t)FILE_BYTES_MAX + 1u) : NULL;
    ssize_t n = bytes != NULL ? read_up_to(fd, bytes, (size_t)FILE_BYTES_MAX + 1u) : -1;
    if (fd >= 0) {
        result = bytes == NULL ? FILE_NO_MEMORY : n < 0 ? FILE_FAILED : judge(bytes, (size_t)n);
        close(fd);
    }
    if (result != FILE_OK) {
        free(bytes);
        return result;
    }
    out->endings = endings_detect(bytes, (size_t)n);
    out->n = (uint32_t)(out->endings == ENDINGS_CRLF ? endings_to_lf(bytes, (size_t)n) : (size_t)n);
    out->text = bytes;
    return FILE_OK;
}

static bool write_all(int fd, const char *bytes, size_t n) {
    size_t done = 0;
    while (done < n) {
        ssize_t put = write(fd, bytes + done, n - done);
        if (put == 0 || (put < 0 && errno != EINTR)) {
            return false;
        }
        done += put > 0 ? (size_t)put : 0;
    }
    return true;
}

/* The bytes written to a new file `temporary` with the rights `mode`, made
 * sure of on the disk, and renamed to `path`. On failure the new file is
 * removed and `path` is as it was; errno says why. */
static bool write_then_rename(const char *temporary, const char *path, mode_t mode, const char *bytes, size_t n) {
    int fd = (unlink(temporary), open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode)); /* one left by a run that died is ours to replace */
    bool written = fd >= 0 && write_all(fd, bytes, n) && fsync(fd) == 0;
    int failed_with = errno;
    if (fd >= 0 && close(fd) != 0 && written) {
        written = false, failed_with = errno;
    }
    if (written && rename(temporary, path) == 0) {
        return true;
    }
    failed_with = written ? errno : failed_with;
    if (fd >= 0) {
        (void)unlink(temporary);
    }
    errno = failed_with;
    return false;
}

/* The path a save really goes to: where a link leads, so that the link stays one. False when it is too long. */
static bool settle_the_path(const char *path, char *settled) {
    char real[PATH_MAX];
    const char *use = realpath(path, real) != NULL ? real : path;
    if (strlen(use) >= NAMES_PATH) {
        return false;
    }
    strcpy(settled, use);
    return true;
}

/* The rights a file written at `path` gets: the ones it has, or the usual ones for a new file. */
static mode_t rights_for(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 ? st.st_mode & 0777u : 0644u;
}

enum file_result file_write(const char *path, const char *text, uint32_t n, enum endings endings) {
    char settled[NAMES_PATH], temporary[NAMES_PATH];
    char *crlf = endings == ENDINGS_CRLF ? malloc(endings_crlf_size(text, n) + 1u) : NULL;
    size_t bytes = crlf != NULL ? endings_from_lf(text, n, crlf) : n;
    bool written = false;
    if (endings == ENDINGS_CRLF && crlf == NULL) {
        return FILE_NO_MEMORY;
    }
    if (!settle_the_path(path, settled) || !names_temporary(settled, (unsigned)getpid(), temporary)) {
        errno = ENAMETOOLONG;
    } else {
        written = write_then_rename(temporary, settled, rights_for(settled), crlf != NULL ? crlf : text, bytes);
    }
    free(crlf);
    return written ? FILE_OK : FILE_FAILED;
}

const char *file_said(enum file_result r) {
    static const char *const said[FILE_RESULTS] = {
        [FILE_OK] = "",
        [FILE_MISSING] = "there is no such file",
        [FILE_FAILED] = "the system refused",
        [FILE_NOT_PLAIN] = "it is not a file of text (a folder or a device)",
        [FILE_TOO_LARGE] = "it is larger than 16 MiB",
        [FILE_BINARY] = "it is not text (it holds NUL bytes)",
        [FILE_NOT_UTF8] = "it is not UTF-8 text, and is left as it is",
        [FILE_NO_MEMORY] = "there is not enough memory",
    };
    return r < FILE_RESULTS ? said[r] : "";
}
