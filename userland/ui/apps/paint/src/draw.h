/* draw — what a paint program puts on a picture (plan E5.2), with no window:
 * a pen's stamp, straight lines, rectangles, ellipses, a flood of colour and
 * the colour under a point. The picture is a canvas of opaque pixels.
 *
 * **Every call clips to the picture.** A point may be anywhere an int32_t
 * reaches: what lies outside draws nothing, costs no more than the picture's
 * own width or height in steps, and never overflows. Pure. */
#ifndef RIO_PAINT_DRAW_H
#define RIO_PAINT_DRAW_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define DRAW_SIZE_MAX 64 /* a pen's widest; wider is taken as this, less than 1 as 1 */

struct draw_point {
    int32_t x, y;
};

/* What draws: a round tip `size` pixels across in one colour. `filled` is a
 * rectangle's and an ellipse's: the inside too, not only the outline. */
struct draw_pen {
    int32_t size;
    canvas_color color;
    bool filled;
};

/* The pen's tip put down once: a disc `size` across, the point at its middle
 * (for an even size the middle is the pixel right of and under the centre).
 * Size 1 is the one pixel, 2 a square of four, 3 one of nine; from 4 up it
 * is round. */
void draw_stamp(struct canvas *c, struct draw_point at, const struct draw_pen *pen);

/* A straight line from a to b, both ends drawn: the tip put down at every
 * step of the longer axis, the other axis rounded to the nearest pixel. The
 * same pixels whatever part of the line the picture holds. */
void draw_line(struct canvas *c, struct draw_point a, struct draw_point b, const struct draw_pen *pen);

/* The rectangle with a and b at opposite corners, in any order: its four
 * sides drawn with the pen, and with `filled` every pixel between them. Two
 * equal corners are one stamp; corners in one row or column a line. */
void draw_rect(struct canvas *c, struct draw_point a, struct draw_point b, const struct draw_pen *pen);

/* The ellipse that fills the same box: its outline one pixel thin (the pixels
 * of it that have a neighbour outside, above, below or beside) drawn with the
 * pen, and with `filled` its inside. A pixel is in the ellipse when its
 * centre is, so a very flat one of an even height stops a little short of
 * its box's ends. A box one pixel wide or high is a line, one pixel both
 * ways a stamp. */
void draw_ellipse(struct canvas *c, struct draw_point a, struct draw_point b, const struct draw_pen *pen);

/* Every pixel that can be reached from `at` through pixels of exactly its
 * colour (up, down, left, right) is given `color`. The number changed: 0 when
 * `at` is outside the picture or already has the colour; -1 with no memory.
 *
 * Not recursive: a queue of the picture's own size in pixels, which is
 * enough for any picture because a pixel is coloured when it enters the
 * queue and so enters once. */
int64_t draw_flood(struct canvas *c, struct draw_point at, canvas_color color);

/* The colour at a point; false outside the picture, with *color left alone. */
bool draw_pick(const struct canvas *c, struct draw_point at, canvas_color *color);

/* The part of the picture a line, rectangle or ellipse between a and b can
 * have touched with a pen of this size: what to show again. No width when
 * none of it is in the picture. */
struct canvas_rect draw_bounds(const struct canvas *c, struct draw_point a, struct draw_point b, int32_t size);

/* The smallest rectangle that holds both; one with no width or height counts for nothing. */
struct canvas_rect draw_union(struct canvas_rect a, struct canvas_rect b);

#endif
