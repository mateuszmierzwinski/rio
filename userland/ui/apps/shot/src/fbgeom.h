/* fbgeom: what /dev/fb0 says of itself, checked before a byte of it is
 * read, and its pixels taken as a picture. The facts are vncd's
 * (userland/quokkaos/internal/adapters/fbdev): the two FBIOGET ioctls'
 * structures read by byte offset, 32-bit XRGB only, the shown picture at
 * the mapping's start, its rows `stride` bytes apart. Pure. */
#ifndef RIO_SHOT_FBGEOM_H
#define RIO_SHOT_FBGEOM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define FB_VAR_BYTES 160u /* struct fb_var_screeninfo */
#define FB_FIX_BYTES 80u  /* struct fb_fix_screeninfo on a 64-bit machine */
#define FB_SIDE_MAX 8192
#define FB_PIXELS_MAX (16u << 20) /* what a PNG of ours holds at the most (png.h) */

struct fb_geometry {
    uint32_t width, height, bits;
    uint32_t red_at, green_at, blue_at; /* each channel's first bit */
    uint32_t stride, length;            /* bytes a row, bytes in all */
};

/* The two structures' fields, little-endian, as the device filled them. */
struct fb_geometry fb_geometry_parse(const uint8_t var[FB_VAR_BYTES], const uint8_t fix[FB_FIX_BYTES]);

/* Whether a picture can be taken from such a device: 32-bit XRGB, each
 * side 1 to FB_SIDE_MAX, no more than FB_PIXELS_MAX pixels, rows that hold
 * the width, and all the rows inside the device's length. */
bool fb_geometry_ok(const struct fb_geometry *g);

/* The device's `n` bytes as an opaque picture (out->px from malloc, the
 * caller frees it). False, with nothing allocated, for a geometry that is
 * not ok, fewer bytes than its rows need, or no memory. */
bool fb_picture(const struct fb_geometry *g, const uint8_t *bytes, size_t n, struct canvas *out);

#endif
