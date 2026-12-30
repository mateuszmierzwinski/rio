#define _GNU_SOURCE
#include "store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "png.h"
#include "shotname.h"

/* A folder made 0755 where there is none. 0, or -1 with errno. */
static int make_folder(const char *path) {
    struct stat there;
    if (mkdir(path, 0755) == 0) {
        (void)chmod(path, 0755); /* whatever the umask took off; minikern refuses it on a folder, which loses nothing */
        return 0;
    }
    if (errno != EEXIST || stat(path, &there) != 0) {
        return -1;
    }
    if (!S_ISDIR(there.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    return 0;
}

int store_folder(const char *home, char *folder, size_t room) {
    char pictures[SHOT_PATH_MAX];
    if (!shot_pictures_folder(home, pictures, sizeof pictures) || !shot_folder(home, folder, room)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return make_folder(pictures) == 0 ? make_folder(folder) : -1;
}

/* A file nothing had the name of, open for writing; its path in `path`. -1 with errno when none could be made. */
static int new_file(const char *folder, const struct tm *when, char *path, size_t room) {
    for (uint32_t number = 1; number <= SHOT_NUMBER_MAX; number++) {
        int fd;
        if (!shot_path(folder, when, number, path, room)) {
            errno = ENAMETOOLONG;
            return -1;
        }
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (fd >= 0 || errno != EEXIST) {
            return fd;
        }
    }
    errno = EEXIST;
    return -1;
}

/* All `n` bytes written, however many writes it takes. */
static bool write_all(int fd, const uint8_t *bytes, size_t n) {
    for (size_t done = 0; done < n;) {
        ssize_t wrote = write(fd, bytes + done, n - done);
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        if (wrote <= 0) {
            return false;
        }
        done += (size_t)wrote;
    }
    return true;
}

int store_new(const char *folder, const struct tm *when, const struct canvas *picture, char *path, size_t room) {
    size_t n = 0;
    uint8_t *file = png_encode(picture, &n);
    int fd = file != NULL ? new_file(folder, when, path, room) : -1;
    int failed = file == NULL ? EINVAL : fd < 0 ? errno : 0;
    if (fd >= 0 && (!write_all(fd, file, n) || fchmod(fd, 0644) != 0)) {
        failed = errno != 0 ? errno : EIO;
    }
    if (fd >= 0 && close(fd) != 0 && failed == 0) {
        failed = errno;
    }
    if (fd >= 0 && failed != 0) {
        (void)unlink(path); /* this call made it, and it is not whole */
    }
    free(file);
    errno = failed;
    return failed == 0 ? 0 : -1;
}

int store_over(const char *path, const struct canvas *picture) {
    return png_save(picture, path);
}
