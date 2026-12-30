/* render: the marks drawn into a picture, at the picture's own size: the
 * same call makes the sheet the window shows scaled down and the picture
 * that is saved. Lines are paint's (draw.h), heads and text the canvas's.
 *
 * A highlighter's stroke is drawn whole into a layer of its own and laid
 * over the picture once, at a part of its colour: where it crosses itself
 * it is no darker, and what is under it stays readable. A label is its
 * words in its colour inside a thin line of the opposite shade, so that it
 * reads on any ground. */
#ifndef RIO_SHOT_RENDER_H
#define RIO_SHOT_RENDER_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "marks.h"
#include "text.h"

#define RENDER_HIGHLIGHT_OPACITY 105 /* of 255 */

/* The three corners of an arrow's head, its tip at `head`, pointing away
 * from `tail`, for a line `size` thick: x and y of each in turn. False,
 * with `xy` left alone, when the two ends are one point: no direction. */
bool render_arrow_head(struct geom_point tail, struct geom_point head, int32_t size, float xy[6]);

/* How long an arrow's head is for a line `size` thick. */
int32_t render_arrow_head_length(int32_t size);

/* Black for a light colour, white for a dark one: what a label's thin outline is drawn in. */
canvas_color render_contrast(canvas_color colour);

/* How large a label's words are drawn at `px` pixels a line. With no font
 * (a test), a fixed width a byte. Words of no length have no width. */
void render_label_size(const struct canvas_font *font, int32_t px, const char *text, int32_t *width, int32_t *height);

/* One mark drawn. A label needs the font; with none it is left out. */
void render_mark(struct canvas *c, const struct mark *k, const struct canvas_font *font);

/* Every mark on the list that is not erased, the oldest first. */
void render_marks(struct canvas *c, const struct marks *m, const struct canvas_font *font);

/* The open mark, if any; a label with a caret after its words. */
void render_open(struct canvas *c, const struct marks *m, const struct canvas_font *font);

#endif
