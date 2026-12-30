/* select — the selection of an image editor (plan E5.3): which of the
 * document's pixels the tools and the fills may change. A mask of one byte a
 * pixel, 255 in and 0 out, made of rectangles, ellipses, free polygons (the
 * lasso) and areas of like colour (the magic wand), each put in place of,
 * added to or taken from what was selected. No window, no file. Pure.
 *
 * **With nothing selected everything may be changed** (`any` false): that is
 * select_covers. select_holds is the mask alone, for the outline.
 *
 * Every shape clips to the document; a point may be anywhere an int32_t reaches. */
#ifndef RIO_IMAGE_SELECT_H
#define RIO_IMAGE_SELECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"
#include "draw.h"

#define SELECT_POINTS_MAX 4096u /* a polygon's corners at the most; the rest are left out */
#define SELECT_TOLERANCE_MAX 255u

enum select_mode { SELECT_REPLACE, SELECT_ADD, SELECT_SUBTRACT };

struct selection {
    uint8_t *mask; /* width x height, 255 selected, 0 not */
    int32_t width, height;
    bool any;      /* at least one pixel is selected */
};

/* A selection for a width x height document, nothing selected. False with no memory. Nothing is freed first. */
bool select_begin(struct selection *s, int32_t width, int32_t height);
void select_end(struct selection *s);

/* A copy with a mask of its own; false with no memory (`to` is then empty). */
bool select_copy(struct selection *to, const struct selection *from);

void select_none(struct selection *s);
void select_all(struct selection *s);

/* What was selected is not and what was not is; with nothing selected, everything. */
void select_invert(struct selection *s);

/* The rectangle with a and b at opposite corners, both in it. False with no memory, the selection as it was. */
bool select_rect(struct selection *s, struct draw_point a, struct draw_point b, enum select_mode mode);

/* The ellipse that fills the same box: the pixels whose centre is in it. */
bool select_ellipse(struct selection *s, struct draw_point a, struct draw_point b, enum select_mode mode);

/* The polygon through `n` corners, closed from the last to the first: the
 * pixels whose centre is inside by the even-odd rule. Fewer than three
 * corners hold nothing; corners past SELECT_POINTS_MAX are left out. */
bool select_polygon(struct selection *s, const struct draw_point *corner, size_t n, enum select_mode mode);

/* How unlike two straight pixels are: the largest difference of any of the
 * four channels, 0..255. Two wholly see-through ones are alike whatever
 * colour hides in them. */
uint32_t select_distance(uint32_t a, uint32_t b);

/* Every pixel of a width x height picture that can be reached from `at`
 * (up, down, left, right) through pixels no more than `tolerance` unlike the
 * one at `at` is set to 255 in `out` (width x height bytes; the others are
 * left alone). How many: 0 for a point outside; -1 with no memory. Not
 * recursive: a queue of the picture's size, each pixel entering once. */
int64_t select_flood(const uint32_t *px, int32_t width, int32_t height, struct draw_point at, uint32_t tolerance,
                     uint8_t *out);

/* The magic wand: select_flood over `px` (the document's size) as a shape. */
bool select_wand(struct selection *s, const uint32_t *px, struct draw_point at, uint32_t tolerance,
                 enum select_mode mode);

/* The selection moved by (dx, dy); what leaves the document is lost. */
bool select_shift(struct selection *s, int32_t dx, int32_t dy);

/* Whether (x, y) is in the document and selected. */
bool select_holds(const struct selection *s, int32_t x, int32_t y);

/* Whether (x, y) may be changed: in the document, and selected or nothing is. */
bool select_covers(const struct selection *s, int32_t x, int32_t y);

/* The smallest rectangle holding everything selected; no size with nothing selected. */
struct canvas_rect select_bounds(const struct selection *s);

/* Where an operation acts: the bounds, or the whole document with nothing selected. */
struct canvas_rect select_area(const struct selection *s);

#endif
