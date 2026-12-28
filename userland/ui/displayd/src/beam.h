/* beam — where the display's beam is, so that a copy into the frame it scans is never crossed by it.
 *
 * displayd shows a frame by copying what changed from its back buffer into the framebuffer the
 * controller scans (/dev/fb0). Copied at any moment, a rectangle the beam is inside of comes out
 * half old and half new for one scan: a tear, seen as a line through a film (Matt, 2026-12-28:
 * "barely noticeable, but present"). The kernel says when the last vsync was and at what rate they
 * come (/proc/display: vsync_last_us, refresh_mhz); from those the beam's row at any moment follows,
 * and a rectangle is copied when the beam is above it (the copy, row by row from the top, is many
 * times faster than the beam and stays ahead) or already below it.
 *
 * The vsync is taken to come as the blank begins, the first picture row a blank's length later
 * (a twenty-fifth of the frame's lines, at 720p and 1080p alike); the margins cover a little more
 * than the doubt in that. Pure arithmetic: tested on the host. */
#ifndef RIO_DISPLAYD_BEAM_H
#define RIO_DISPLAYD_BEAM_H

#include <stdbool.h>
#include <stdint.h>

struct beam {
    uint64_t vsync_us;    /* a vsync, on the clock `now` is read from; 0: not known */
    uint32_t refresh_mhz; /* vsyncs a second, in thousandths */
    int32_t height;       /* the picture's rows */
};

/* The picture row the beam is on at `now_us`: below 0 in the blank, before the first row. The
 * frame's lines are the picture's and a twenty-fourth more. INT32_MIN when the beam is not known. */
int32_t beam_row(const struct beam *b, uint64_t now_us);

/* How long to wait, in microseconds, before rows [y, y + h) are copied: 0 when the beam is above
 * them by a margin or past them, else until it is past them (for rows that reach the picture's
 * end: until the blank begins). 0 when the beam is not known. Never more than a frame. */
uint32_t beam_wait_us(const struct beam *b, uint64_t now_us, int32_t y, int32_t h);

#endif
