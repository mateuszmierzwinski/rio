/* fromlist — a program's list (canvas/list.h) as the renderer's quads (plan
 * E2.17, its second step).
 *
 * What a program said it draws becomes what the GPU draws: a fill a quad, a
 * rounded rectangle a shape quad, each glyph of its words a quad that samples
 * the glyph atlas (canvas/glyphs.h). Pure, like the draw list it fills: no
 * GPU here, so it is tested on the host; the picture it makes on the board
 * is judged against canvas_list_replay's.
 *
 * Colours come premultiplied (the canvas's) and go straight (the draw
 * list's). Glyphs sit at quarter pixels, the canvas's at the exact one. */
#ifndef RIO_ACCEL_FROMLIST_H
#define RIO_ACCEL_FROMLIST_H

#include <stdint.h>

#include "drawlist.h"
#include "glyphs.h"
#include "list.h"

struct accel_from {
    const struct canvas_font *const *fonts; /* the fonts a list's numbers name */
    uint32_t font_count;
    struct canvas_atlas *atlas; /* where glyphs are kept */
    uint32_t atlas_texture;     /* the atlas as the renderer knows it */
    float x, y;                 /* where the program's (0, 0) lies on the target */
    uint32_t pixels;            /* the window's own picture, for its pixels items; 0: none, such items draw nothing */
    int32_t pixels_w, pixels_h; /* that picture's size */
    uint32_t left_out;          /* what found no shape: glyphs and triangles without room in the atlas, triangles too large to keep */
};

/* Every item of `in`, in order, added to `out`. As the list's replay does, it
 * skips what is not sound: a kind that is none, words outside the pool, a
 * font that is not one of `how->fonts`. */
void accel_from_list(struct accel_list *out, const struct canvas_list *in, struct accel_from *how);

/* A premultiplied colour as a straight one. */
uint32_t accel_straight(canvas_color premultiplied);

#endif
