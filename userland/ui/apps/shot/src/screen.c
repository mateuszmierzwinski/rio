#define _GNU_SOURCE
#include "screen.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fbgeom.h"
#include "winlist.h"

#define FBIOGET_VSCREENINFO 0x4600
#define FBIOGET_FSCREENINFO 0x4602
#define STATUS_ROOM 512u
#define LIST_ROOM (16u << 10)
#define POLL_MS 10

/* The device's geometry as it says it; false with errno when it will not say. */
static bool geometry_of(int fd, struct fb_geometry *g) {
    uint8_t var[FB_VAR_BYTES] = {0}, fix[FB_FIX_BYTES] = {0};
    if (ioctl(fd, FBIOGET_VSCREENINFO, var) != 0 || ioctl(fd, FBIOGET_FSCREENINFO, fix) != 0) {
        return false;
    }
    *g = fb_geometry_parse(var, fix);
    return true;
}

/* The pixels of an open device copied out through a mapping that is let go again. */
static int picture_of(int fd, const struct fb_geometry *g, struct canvas *out) {
    size_t bytes = (size_t)g->stride * g->height;
    const uint8_t *shown = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
    bool taken;
    if (shown == MAP_FAILED) {
        return -1;
    }
    taken = fb_picture(g, shown, bytes, out);
    (void)munmap((void *)shown, bytes);
    if (!taken) {
        errno = ENOMEM;
    }
    return taken ? 0 : -1;
}

int screen_read(const char *device, struct canvas *out) {
    struct fb_geometry g;
    int fd = open(device, O_RDONLY | O_CLOEXEC), result = -1, failed;
    if (fd < 0) {
        return -1;
    }
    if (!geometry_of(fd, &g)) {
        failed = errno;
    } else if (!fb_geometry_ok(&g)) {
        failed = EINVAL;
    } else {
        result = picture_of(fd, &g, out);
        failed = result == 0 ? 0 : errno;
    }
    (void)close(fd);
    errno = failed;
    return result;
}

/* A small file's first bytes; how many, 0 when it cannot be read. */
static size_t read_small(const char *path, char *into, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    size_t have = 0;
    ssize_t got = 1;
    while (fd >= 0 && got > 0 && have < room) {
        got = read(fd, into + have, room - have);
        have += got > 0 ? (size_t)got : 0u;
    }
    if (fd >= 0) {
        (void)close(fd);
    }
    return have;
}

/* When a file was last written, as one number; 0 when there is no file. */
static int64_t written_at(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        return 0;
    }
    return (int64_t)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec + 1;
}

/* Waits until the list is there and is not the one of `before`, SCREEN_ANSWER_MS at the most. */
static void wait_for_the_list(const char *list_path, int64_t before) {
    const struct timespec nap = {0, POLL_MS * 1000000L};
    for (int waited = 0; waited < SCREEN_ANSWER_MS; waited += POLL_MS) {
        int64_t now = written_at(list_path);
        if (now != 0 && now != before) {
            return;
        }
        (void)nanosleep(&nap, NULL);
    }
}

bool screen_refresh(const char *status_path, const char *list_path) {
    char status[STATUS_ROOM];
    int32_t server = winlist_server_pid(status, read_small(status_path, status, sizeof status));
    int64_t before = written_at(list_path);
    if (server == 0 || kill((pid_t)server, SIGWINCH) != 0) {
        return false;
    }
    wait_for_the_list(list_path, before);
    return true;
}

uint32_t screen_windows(const char *status_path, const char *list_path, int32_t width, int32_t height,
                        struct canvas_rect *out, uint32_t room) {
    static char list[LIST_ROOM];
    if (!screen_refresh(status_path, list_path)) {
        return 0; /* nobody to ask: a list that is there is an old one */
    }
    return winlist_parse(list, read_small(list_path, list, sizeof list), width, height, out, room);
}
