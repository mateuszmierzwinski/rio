/* motion_camera — the kit's camera reader (plan E5.23): it opens the
 * camera, asks for its smallest uncompressed size, reads pictures, reduces
 * each to luma, gives it to the pure half (motion.h) and keeps the latest
 * moves and outline for a game to look at.
 *
 * **A game's loop never waits for the camera.** Everything that can wait
 * (opening the device, settling a size, reading a picture: the kernel's
 * read blocks until a picture is whole, kernel/usbvideo.h) is done by one
 * thread of the reader's own, begun by motion_camera_start and ended and
 * joined by motion_camera_stop. motion_camera_look copies what the thread
 * last made, under a lock held only for the copy.
 *
 * No camera, a camera another program holds (the kernel gives it to one
 * program at a time: WebCam), and a camera pulled out are states a game
 * shows in a few words (motion_camera_words) while it goes on with the
 * keyboard; the thread looks again every MOTION_CAMERA_RETRY_MS, so a
 * camera plugged in or let go later is found.
 *
 * **Nothing from the camera leaves this file.** A picture is read into one
 * buffer, reduced, judged and overwritten by the next; it is never written
 * to a file, sent, or logged, and the buffers are cleared when the camera
 * goes and when the reader stops. What a game gets is the moves and a
 * one-bit outline. */
#ifndef RIO_GAMES_MOTION_CAMERA_H
#define RIO_GAMES_MOTION_CAMERA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "motion.h"
#include "motion_luma.h"

#define MOTION_CAMERA_MODES 40u      /* sizes a camera may offer: the kernel's VIDEO_MODES */
#define MOTION_CAMERA_RETRY_MS 500   /* how often a camera that is not there is looked for */
#define MOTION_CAMERA_WAIT_MS 100    /* how long one wait for a picture is: the thread sees a stop within this */
#define MOTION_CAMERA_SILENT_MS 3000 /* a camera that gives no picture for this long is let go and looked for again */
#define MOTION_CAMERA_IN_USE (-16)   /* what a device answers when another program holds it: -EBUSY */

enum motion_camera_state {
    MOTION_CAMERA_OFF,   /* no reader: the game was told to play without (-nocamera) */
    MOTION_CAMERA_NONE,  /* no camera is plugged in, or it was pulled out */
    MOTION_CAMERA_BUSY,  /* another program holds the camera */
    MOTION_CAMERA_UNFIT, /* the camera offers no uncompressed size the kit can reduce */
    MOTION_CAMERA_ON,    /* pictures are coming */
};

/* A camera, as the reader uses one. The board's is motion_camera_board();
 * a test gives its own. Every call is made from the reader's thread only. */
struct motion_camera_device {
    void *self;
    /* Opens the camera: 0, or a negative errno (MOTION_CAMERA_IN_USE when another program holds it). */
    int (*open)(void *self);
    /* The sizes it offers into `offered` (room for `room`): how many, or a negative errno. */
    int (*modes)(void *self, struct motion_luma_mode *offered, uint32_t room);
    /* Settles `mode` and starts the pictures: the most bytes one takes, or a negative errno. */
    long (*begin)(void *self, const struct motion_luma_mode *mode);
    /* Waits up to `wait_ms` for a picture newer than the last and reads it into `room`: its bytes; 0 when none came; negative when the camera is gone. */
    long (*picture)(void *self, uint8_t *room, size_t bytes, int wait_ms);
    void (*close)(void *self);
    /* The time pictures are stamped with, in milliseconds, never going back. */
    int64_t (*now_ms)(void *self);
};

/* What a game takes each frame. */
struct motion_camera_view {
    enum motion_camera_state state;
    struct motion_moves moves;             /* all nought while the state is not MOTION_CAMERA_ON */
    uint8_t outline[MOTION_OUTLINE_BYTES]; /* motion_outline_at reads it; empty while not on */
    struct motion_vector vectors[MOTION_CELLS]; /* each square's movement in the last second, as a mirror shows it, row by row */
    uint32_t pictures;          /* read since the reader started */
    uint32_t pictures_a_second; /* in the last whole second */
    uint32_t cost_us;           /* the mean time one picture took to reduce and judge in that second, in microseconds */
};

struct motion_camera;

/* A reader on `device`, its thread started. NULL for no device, no memory, or no thread. */
struct motion_camera *motion_camera_start(const struct motion_camera_device *device);

/* The latest state, moves and outline into `view`. Never waits for the
 * camera. A NULL reader gives MOTION_CAMERA_OFF and nothing else. */
void motion_camera_look(struct motion_camera *camera, struct motion_camera_view *view);

/* The thread ended and joined (within about MOTION_CAMERA_WAIT_MS), the camera closed, everything cleared and freed. */
void motion_camera_stop(struct motion_camera *camera);

/* A state in a few words for the player, each saying that the keys work; an empty line for MOTION_CAMERA_ON. */
const char *motion_camera_words(enum motion_camera_state state);

/* The board's camera: /dev/video0, by the kernel's own interface (kernel/usbvideo.h). */
const struct motion_camera_device *motion_camera_board(void);

#endif
