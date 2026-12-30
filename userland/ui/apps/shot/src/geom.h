/* geom: the rectangles of a screenshot, with no screen: what a drag
 * marked, a rectangle cut to the picture, a picture fitted into a place in
 * the window, and a place in the window as a place in the picture. No sum
 * here overflows, whatever the numbers. Pure but for the copy's memory. */
#ifndef RIO_SHOT_GEOM_H
#define RIO_SHOT_GEOM_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

struct geom_point {
    int32_t x, y;
};

/* The rectangle with the two points at opposite corners, in any order. A
 * drag that went nowhere, or along one row or column only, has no area. */
struct canvas_rect geom_of_drag(struct geom_point from, struct geom_point to);

/* The part of `r` inside a picture of width x height. False, with *out left
 * alone, when that part has no area: such a cut is refused, not saved. */
bool geom_crop(struct canvas_rect r, int32_t width, int32_t height, struct canvas_rect *out);

/* The part `r` of a picture as a picture of its own (out->px from malloc).
 * False for a cut geom_crop refuses, a picture with no pixels, or no memory. */
bool geom_cut(const struct canvas *from, struct canvas_rect r, struct canvas *out);

/* The smallest rectangle that holds both; one with no area counts for nothing. */
struct canvas_rect geom_union(struct canvas_rect a, struct canvas_rect b);

/* Where a width x height picture stands in `room`: as large as fits with
 * its proportions kept, never larger than it is, in the middle. No width
 * for a picture or a room with no area. */
struct canvas_rect geom_fit(struct canvas_rect room, int32_t width, int32_t height);

bool geom_inside(struct canvas_rect r, int32_t x, int32_t y);

/* The pixel of a width x height picture shown at (x, y) of the window,
 * when the picture is drawn scaled into `shown`. A place outside `shown`
 * is taken as the nearest inside. False, with *out left alone, when
 * `shown` or the picture has no area. */
bool geom_to_picture(struct canvas_rect shown, int32_t width, int32_t height, int32_t x, int32_t y, struct geom_point *out);

#endif
