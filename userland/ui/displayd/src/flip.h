/* flip — the display's own two buffers, shown in turn at a vsync (plan E2.15).
 *
 * displayd drew into a back buffer and copied what changed into the frame the controller scans,
 * which tears when the beam is in the copy (beam.h makes the copy wait instead). Here the frame the
 * GPU finished is itself what the controller scans next: two buffers of the display card
 * (/dev/dri/card1, the kernel's kmsdev), each a buffer the GPU draws into, and a page flip a frame
 * that the controller takes at its vsync. Nothing is copied and nothing can tear.
 *
 * The requests are the DRM interface's (their layouts are that interface's facts, as Linux's
 * drm_mode.h has them); the kernel answers them as vkms does. Only on the board: no host test opens
 * a display card. */
#ifndef RIO_DISPLAYD_FLIP_H
#define RIO_DISPLAYD_FLIP_H

#include <stdbool.h>
#include <stdint.h>

struct flip_buffer {
    uint32_t handle, framebuffer;
    int dmabuf;    /* the buffer as the GPU takes it; the flip's to close */
    uint32_t *map; /* its pixels for a processor (uncached memory: slow to read) */
};

struct flip {
    int card; /* -1: not open */
    uint32_t crtc, connector;
    int32_t width, height;
    uint32_t pitch; /* bytes a row */
    uint64_t bytes;
    struct flip_buffer buffer[2];
    bool shown;        /* one of the buffers is on the screen (until then the console's picture is) */
    uint32_t showing;  /* which was shown last */
    bool waiting;      /* a flip was asked for and its event has not been read */
    uint64_t asked, taken, timed_out;
};

/* Opens the card and makes the two buffers of `width` x `height` (four bytes a pixel) and their
 * framebuffers; the console's picture stays on the screen until the first flip_show. False, with everything let go and the reason on stderr, when
 * the card is not there, is somebody's, or refuses a step: the caller goes on as before. */
bool flip_open(struct flip *f, int32_t width, int32_t height);

/* Buffer `which` (0 or 1) is shown: the first time at once, in the mode the card runs; after that
 * from the next vsync on, with an event to wait for. False when the card refuses. */
bool flip_show(struct flip *f, uint32_t which);

/* Waits until the flip asked for was taken (its event), at most `milliseconds`. True when it was,
 * or when none was asked for. */
bool flip_wait(struct flip *f, int milliseconds);

/* Everything let go; the console's own picture is shown again when the card is closed. */
void flip_close(struct flip *f);

#endif
