/* fileio — see fileio.h. */
#define _GNU_SOURCE
#include "fileio.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* How long an open file is when it is a plain one of 1..most bytes; 0 with errno else. */
static size_t length_of(FILE *f, size_t most) {
    struct stat st;
    if (fstat(fileno(f), &st) != 0) {
        return 0;
    }
    if (!S_ISREG(st.st_mode) || st.st_size <= 0) {
        errno = EINVAL;
        return 0;
    }
    if ((uint64_t)st.st_size > most) {
        errno = EFBIG;
        return 0;
    }
    return (size_t)st.st_size;
}

uint8_t *fileio_read(const char *path, size_t most, size_t *n) {
    FILE *f = fopen(path, "rb");
    size_t length = f != NULL ? length_of(f, most) : 0;
    uint8_t *bytes = length != 0 ? malloc(length) : NULL;
    int failed = bytes == NULL ? errno : 0;
    *n = 0;
    if (bytes != NULL && fread(bytes, 1, length, f) != length) {
        failed = EIO;
        free(bytes);
        bytes = NULL;
    }
    if (f != NULL) {
        fclose(f);
    }
    *n = bytes != NULL ? length : 0;
    errno = failed;
    return bytes;
}

/* `n` bytes written as a new file at `path`. 0, or -1 with errno. */
static int write_new(const char *path, const uint8_t *bytes, size_t n) {
    FILE *f = fopen(path, "wb");
    bool written = f != NULL && fwrite(bytes, 1, n, f) == n;
    int failed = written ? 0 : errno;
    if (f != NULL && fclose(f) != 0 && written) {
        failed = errno;
    }
    errno = failed;
    return failed == 0 ? 0 : -1;
}

int fileio_write(const char *path, const uint8_t *bytes, size_t n) {
    char beside[1024];
    int failed = 0;
    if (snprintf(beside, sizeof beside, "%s.part", path) >= (int)sizeof beside) {
        failed = ENAMETOOLONG;
    } else if (write_new(beside, bytes, n) != 0 || rename(beside, path) != 0) {
        failed = errno;
        (void)unlink(beside);
    }
    errno = failed;
    return failed == 0 ? 0 : -1;
}

bool fileio_is_named(const char *path, const char *ending) {
    size_t n = strlen(path), e = strlen(ending);
    return n > e && path[n - e - 1u] != '/' && strcasecmp(path + n - e, ending) == 0;
}

bool fileio_name(char *path, size_t room, const char *ending) {
    size_t n = strlen(path), e = strlen(ending);
    if (fileio_is_named(path, ending)) {
        return true;
    }
    if (n + e + 1u > room) {
        return false;
    }
    memcpy(path + n, ending, e + 1u);
    return true;
}
