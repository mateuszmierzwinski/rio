/* motion_luma — a camera's uncompressed picture made the 160 by 120 luma
 * samples the kit reads (plan E5.23), and which of a camera's sizes to ask
 * for: the smallest uncompressed one, since the kit looks at 19,200 samples
 * whatever it is given. Only the luma is touched; nothing is decoded. Pure. */
#ifndef RIO_GAMES_MOTION_LUMA_H
#define RIO_GAMES_MOTION_LUMA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "motion.h"

#define MOTION_LUMA_YUYV 2u     /* the kernel's VIDEO_YUY2: two samples in four bytes, Y0 U Y1 V */
#define MOTION_LUMA_FPS_LEAST 25u /* a size offered this fast is fast enough to play by */
#define MOTION_LUMA_SIDE_MOST 4096u

/* One of the sizes a camera offers, as the kernel says it (struct video_mode). */
struct motion_luma_mode {
    uint32_t format, width, height;
    uint32_t fps; /* the fastest the camera offers it */
};

/* Whether a size can be reduced: uncompressed, a whole number of times
 * MOTION_W across and MOTION_H down, and no larger than MOTION_LUMA_SIDE_MOST. */
bool motion_luma_fits(const struct motion_luma_mode *mode);

/* The size to ask a camera for: of those that can be reduced, the one with
 * the fewest samples that comes MOTION_LUMA_FPS_LEAST times a second or
 * more; when none is that fast, the fastest. False when none can be reduced. */
bool motion_luma_choose(const struct motion_luma_mode *offered, uint32_t count, struct motion_luma_mode *chosen);

/* The bytes of one picture of a size; 0 for one that cannot be reduced. */
size_t motion_luma_bytes(const struct motion_luma_mode *mode);

/* A picture of `mode` reduced into `luma`: each sample the mean of the luma
 * of its block, of which every second row is read when the block is four
 * rows high or more (a 640 by 480 picture costs 153,600 reads, not 307,200;
 * eight samples still average the camera's noise well down). False, with nothing written, for no picture, no room, a
 * size that cannot be reduced, or fewer bytes than the size takes. */
bool motion_luma_reduce(const uint8_t *yuyv, size_t bytes, const struct motion_luma_mode *mode, uint8_t luma[MOTION_PIXELS]);

#endif
