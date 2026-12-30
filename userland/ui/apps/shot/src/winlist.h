/* winlist: the display server's two small files as rio-shot reads them,
 * with no disk. /run/displayd.status begins "pid: N"; /run/displayd.shot-windows
 * has one line a visible window, the topmost first, "X Y WIDTH HEIGHT" as
 * decimal whole numbers in screen pixels.
 *
 * **The files are somebody else's words**: a line that is anything but four
 * numbers of a sane size is skipped, nothing is read past the bytes given,
 * and no sum of what they say can overflow. Pure. */
#ifndef RIO_SHOT_WINLIST_H
#define RIO_SHOT_WINLIST_H

#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define WINLIST_MAX 64u       /* windows kept; lines after them are not read */
#define WINLIST_LINE_MAX 96u  /* a longer line is skipped whole */
#define WINLIST_REACH 1000000 /* a number further from 0 than this makes its line skipped */

/* The server's pid from the status file's first line, "pid: N". 0 for a
 * text that does not begin so, or a pid that is none (below 2, or more
 * than a pid can be). */
int32_t winlist_server_pid(const char *text, size_t n);

/* The windows of `n` bytes of the list, each clipped to a screen of
 * width x height, in the file's order. How many were put in `out` (at most
 * `room`, and at most WINLIST_MAX). Skipped: a line that is not exactly
 * four numbers, one with a width or height below 1, one that lies wholly
 * off the screen. */
uint32_t winlist_parse(const char *text, size_t n, int32_t width, int32_t height, struct canvas_rect *out, uint32_t room);

/* The first (topmost) window that holds the point; the whole screen when none does. */
struct canvas_rect winlist_at(const struct canvas_rect *window, uint32_t windows, int32_t x, int32_t y, int32_t width,
                              int32_t height);

#endif
