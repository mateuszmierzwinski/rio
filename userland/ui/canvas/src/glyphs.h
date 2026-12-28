/* glyphs — each glyph rasterised once and kept in one picture (plan E2.17).
 *
 * The canvas rasterises a glyph every time it is drawn. For the GPU a glyph
 * is a quad that samples its coverage from an atlas: one picture of many
 * glyphs, each made the first time it is asked for. A glyph is kept by its
 * font, code point, size and where in a pixel it starts, to a quarter of a
 * pixel (the canvas keeps the exact offset; a quarter is what the eye tells
 * apart, and it is what lets a glyph be kept at all).
 *
 * Pure: the atlas is bytes of coverage and a table; whoever draws uploads
 * the rows that changed (`changed_from` .. `changed_to`) as a texture. */
#ifndef RIO_CANVAS_GLYPHS_H
#define RIO_CANVAS_GLYPHS_H

#include <stdbool.h>
#include <stdint.h>

#include "text.h"

#define CANVAS_ATLAS_GLYPHS 2048u /* places in the table; a power of two */
#define CANVAS_SHIFT_STEPS 4      /* quarters of a pixel */

struct canvas_glyph {
    bool kept;
    uint32_t font, cp;
    uint16_t px_64ths; /* the size, in 64ths of a pixel */
    uint8_t shift;     /* which quarter */
    bool empty;        /* a space: kept so that it is not asked of the font again */
    int16_t x0, y0;    /* its box's corner from the pen on the baseline */
    uint16_t w, h;     /* its box */
    uint16_t at_x, at_y; /* where it lies in the atlas */
};

struct canvas_atlas {
    uint8_t *coverage; /* side x side bytes */
    int32_t side;
    int32_t pen_x, pen_y, row_h; /* the shelf being filled */
    int32_t changed_from, changed_to; /* rows written since canvas_atlas_taken; from == to: none */
    uint32_t count, refused;          /* glyphs kept; glyphs that found no room */
    struct canvas_glyph glyphs[CANVAS_ATLAS_GLYPHS];
};

/* An empty atlas over the caller's side x side bytes (zeroed here). */
void canvas_atlas_init(struct canvas_atlas *a, uint8_t *coverage, int32_t side);

/* The glyph, made if it is new; NULL when there is no room left for it (the
 * table or the picture is full) or the font has nothing of that size. An
 * `empty` glyph is returned for a space: nothing to draw. `shift` is the
 * part of a pixel the pen is at, 0 up to 1. */
const struct canvas_glyph *canvas_atlas_glyph(struct canvas_atlas *a, uint32_t font_number,
                                              const struct canvas_font *f, uint32_t cp, float px, float shift);

/* A small shape kept the same way: `w` x `h` bytes of coverage under a key
 * of the caller's (what the shape is, hashed): found if it was kept before,
 * else copied in. NULL when there is no room. For shapes the renderer has no
 * quad for (a triangle): rasterised once, then a quad like a glyph. `w` and
 * `h` at most CANVAS_GLYPH_MAX. */
const struct canvas_glyph *canvas_atlas_shape(struct canvas_atlas *a, uint32_t key, uint16_t key2, int32_t w, int32_t h,
                                              const uint8_t *coverage);
/* Whether a shape of that key is kept (so that it need not be rasterised to ask). */
bool canvas_atlas_has_shape(struct canvas_atlas *a, uint32_t key, uint16_t key2);

/* The quarter a shift falls in, and that quarter as a shift. */
uint8_t canvas_shift_step(float shift);
float canvas_shift_of(uint8_t step);

/* The rows written so far have been uploaded. */
void canvas_atlas_taken(struct canvas_atlas *a);

#endif
