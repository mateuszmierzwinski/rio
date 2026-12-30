/* rects — rectangle arithmetic for displayd's damage (plan E4.3). Empty is w
 * or h 0 or less; edges are half-open (x .. x + w). */
#ifndef DISPLAYD_RECTS_H
#define DISPLAYD_RECTS_H

#include <stdbool.h>

#include "canvas.h"

bool rect_empty(struct canvas_rect r);
struct canvas_rect rect_intersect(struct canvas_rect a, struct canvas_rect b);
bool rect_overlaps(struct canvas_rect a, struct canvas_rect b);

/* The smallest rectangle holding both; an empty one does not count. */
struct canvas_rect rect_union(struct canvas_rect a, struct canvas_rect b);

/* a with b taken out: up to four pieces into out (above, below, left,
 * right of b); returns how many. */
uint32_t rect_subtract(struct canvas_rect a, struct canvas_rect b, struct canvas_rect out[4]);

/* r grown by n on every side. */
struct canvas_rect rect_grow(struct canvas_rect r, int32_t n);

/* r moved, as little as it takes, to lie inside `area`: into *moved, and
 * true. False, with *moved untouched, when r is wider or higher than the
 * area and no move can do it. */
bool rect_moved_inside(struct canvas_rect r, struct canvas_rect area, struct canvas_rect *moved);

/* Where a new window of w x h goes: the `nth` (from 0) steps down and right
 * from `first`, eight places and then the first again, and **kept on the
 * screen**: a window too tall or wide for its place is moved up or left
 * until its far edge is inside `screen`, but never past the screen's near
 * edge, so its title is always in reach (a tall game opened at the sixth
 * place hung below the screen's foot: 2026-12-30). */
struct canvas_rect rect_cascade(struct canvas_rect first, uint32_t nth, int32_t step, struct canvas_rect screen);

#endif
