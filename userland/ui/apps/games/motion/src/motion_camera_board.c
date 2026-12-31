/* The board's camera for the kit's reader: /dev/video0 by the kernel's own
 * interface (kernel/src/kernel/usbvideo.h: VIDEO_LIST, VIDEO_SETUP,
 * VIDEO_START; a read gives one whole picture, the newest, and blocks until
 * one is there, so the reader polls first and reads only what is ready).
 * The numbers are the kernel's, said again here as rio-webcam says them:
 * the userland does not take the kernel's headers. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "motion_camera.h"

#define VIDEO_LIST 0xc2847601u
#define VIDEO_SETUP 0xc0147602u
#define VIDEO_START 0x00007603u
#define VIDEO_STOP 0x00007604u
#define DEVICE "/dev/video0"
#define FPS_ASKED 30u

_Static_assert(MOTION_CAMERA_IN_USE == -EBUSY, "the kernel answers EBUSY for a camera another program holds");

struct video_list {
    uint32_t count;
    struct motion_luma_mode mode[MOTION_CAMERA_MODES];
};

struct video_setup {
    uint32_t format, width, height, fps, max_bytes;
};

static int camera_fd = -1; /* the reader's thread's only */

static int board_open(void *self) {
    (void)self;
    camera_fd = open(DEVICE, O_RDWR | O_CLOEXEC);
    return camera_fd < 0 ? -errno : 0;
}

static int board_modes(void *self, struct motion_luma_mode *offered, uint32_t room) {
    static struct video_list list;
    uint32_t count;
    (void)self;
    if (ioctl(camera_fd, VIDEO_LIST, &list) != 0) {
        return -errno;
    }
    count = list.count < MOTION_CAMERA_MODES ? list.count : MOTION_CAMERA_MODES;
    count = count < room ? count : room;
    memcpy(offered, list.mode, count * sizeof offered[0]);
    return (int)count;
}

static long board_begin(void *self, const struct motion_luma_mode *mode) {
    struct video_setup setup = {.format = mode->format, .width = mode->width, .height = mode->height,
                                .fps = mode->fps < FPS_ASKED ? mode->fps : FPS_ASKED};
    (void)self;
    (void)ioctl(camera_fd, VIDEO_STOP, 0);
    if (ioctl(camera_fd, VIDEO_SETUP, &setup) != 0 || ioctl(camera_fd, VIDEO_START, 0) != 0) {
        return -errno;
    }
    return (long)setup.max_bytes;
}

static long board_picture(void *self, uint8_t *room, size_t bytes, int wait_ms) {
    struct pollfd ready = {.fd = camera_fd, .events = POLLIN};
    int came = poll(&ready, 1, wait_ms);
    long got;
    (void)self;
    if (came == 0 || (came < 0 && errno == EINTR)) {
        return 0;
    }
    got = came < 0 ? -1 : (long)read(camera_fd, room, bytes);
    return got > 0 ? got : -1;
}

static void board_close(void *self) {
    (void)self;
    if (camera_fd >= 0) {
        (void)ioctl(camera_fd, VIDEO_STOP, 0);
        close(camera_fd);
    }
    camera_fd = -1;
}

static int64_t board_now_ms(void *self) {
    struct timespec t;
    (void)self;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

const struct motion_camera_device *motion_camera_board(void) {
    static const struct motion_camera_device board = {
        .open = board_open, .modes = board_modes, .begin = board_begin,
        .picture = board_picture, .close = board_close, .now_ms = board_now_ms,
    };
    return &board;
}
