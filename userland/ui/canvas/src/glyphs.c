#include "glyphs.h"

#include <string.h>

#define GAP 1 /* a pixel between glyphs, so that a smooth sample does not reach a neighbour */

void canvas_atlas_init(struct canvas_atlas *a, uint8_t *coverage, int32_t side) {
    memset(a, 0, sizeof *a);
    a->coverage = coverage, a->side = side;
    memset(coverage, 0, (size_t)side * (size_t)side);
}

uint8_t canvas_shift_step(float shift) {
    int32_t step = (int32_t)(shift * (float)CANVAS_SHIFT_STEPS + 0.5f);
    return (uint8_t)(step < 0 ? 0 : step >= CANVAS_SHIFT_STEPS ? CANVAS_SHIFT_STEPS - 1 : step);
}

float canvas_shift_of(uint8_t step) {
    return (float)step / (float)CANVAS_SHIFT_STEPS;
}

void canvas_atlas_taken(struct canvas_atlas *a) {
    a->changed_from = a->changed_to = 0;
}

static uint32_t slot_of(uint32_t font, uint32_t cp, uint16_t px_64ths, uint8_t shift) {
    uint32_t h = (font * 0x9e3779b1u) ^ (cp * 0x85ebca6bu) ^ ((uint32_t)px_64ths * 0xc2b2ae35u) ^ ((uint32_t)shift << 27);
    return (h ^ (h >> 15)) & (CANVAS_ATLAS_GLYPHS - 1u);
}

/* The glyph's place in the table: where it is kept, or the free place it would take; NULL when the
 * table is full of others. */
static struct canvas_glyph *place_of(struct canvas_atlas *a, uint32_t font, uint32_t cp, uint16_t px_64ths,
                                     uint8_t shift) {
    uint32_t at = slot_of(font, cp, px_64ths, shift);
    for (uint32_t tries = 0; tries < CANVAS_ATLAS_GLYPHS; tries++, at = (at + 1u) & (CANVAS_ATLAS_GLYPHS - 1u)) {
        struct canvas_glyph *g = &a->glyphs[at];
        if (!g->kept || (g->font == font && g->cp == cp && g->px_64ths == px_64ths && g->shift == shift)) {
            return g;
        }
    }
    return NULL;
}

/* Room for a box on the shelves: on this one, or on a new one under it. */
static bool room_for(struct canvas_atlas *a, int32_t w, int32_t h, uint16_t *x, uint16_t *y) {
    if (a->pen_x + w + GAP > a->side) {
        a->pen_y += a->row_h + GAP, a->pen_x = 0, a->row_h = 0;
    }
    if (w + GAP > a->side || a->pen_y + h > a->side) {
        return false;
    }
    *x = (uint16_t)a->pen_x, *y = (uint16_t)a->pen_y;
    a->pen_x += w + GAP, a->row_h = h > a->row_h ? h : a->row_h;
    return true;
}

static void note_rows(struct canvas_atlas *a, int32_t from, int32_t to) {
    bool none = a->changed_from == a->changed_to;
    a->changed_from = none || from < a->changed_from ? from : a->changed_from;
    a->changed_to = none || to > a->changed_to ? to : a->changed_to;
}

/* The glyph rasterised into the atlas; false when the picture has no room. */
static bool make(struct canvas_atlas *a, struct canvas_glyph *g, const struct canvas_font *f, float px) {
    static uint8_t alpha[CANVAS_GLYPH_MAX * CANVAS_GLYPH_MAX]; /* one thread draws */
    struct canvas_rect box;
    if (!canvas_glyph_coverage(f, g->cp, px, canvas_shift_of(g->shift), alpha, &box)) {
        g->empty = true;
        return true;
    }
    if (!room_for(a, box.w, box.h, &g->at_x, &g->at_y)) {
        return false;
    }
    for (int32_t row = 0; row < box.h; row++) {
        memcpy(a->coverage + (size_t)(g->at_y + row) * (size_t)a->side + g->at_x, alpha + row * box.w, (size_t)box.w);
    }
    g->x0 = (int16_t)box.x, g->y0 = (int16_t)box.y, g->w = (uint16_t)box.w, g->h = (uint16_t)box.h;
    note_rows(a, g->at_y, g->at_y + box.h);
    return true;
}

const struct canvas_glyph *canvas_atlas_glyph(struct canvas_atlas *a, uint32_t font_number,
                                              const struct canvas_font *f, uint32_t cp, float px, float shift) {
    uint16_t px_64ths = px > 0.0f && px < 1000.0f ? (uint16_t)(px * 64.0f + 0.5f) : 0;
    uint8_t step = canvas_shift_step(shift);
    struct canvas_glyph *g = px_64ths != 0 ? place_of(a, font_number, cp, px_64ths, step) : NULL;
    if (g == NULL || g->kept) {
        a->refused += g == NULL ? 1u : 0u;
        return g;
    }
    *g = (struct canvas_glyph){.font = font_number, .cp = cp, .px_64ths = px_64ths, .shift = step};
    if (!make(a, g, f, (float)px_64ths / 64.0f)) {
        a->refused++;
        return NULL;
    }
    g->kept = true, a->count++;
    return g;
}

#define SHAPES 0xfffffffeu /* the "font" of shapes that are not glyphs */

bool canvas_atlas_has_shape(struct canvas_atlas *a, uint32_t key, uint16_t key2) {
    const struct canvas_glyph *g = place_of(a, SHAPES, key, key2, 0);
    return g != NULL && g->kept;
}

const struct canvas_glyph *canvas_atlas_shape(struct canvas_atlas *a, uint32_t key, uint16_t key2, int32_t w, int32_t h,
                                              const uint8_t *coverage) {
    struct canvas_glyph *g = place_of(a, SHAPES, key, key2, 0);
    bool fits = w > 0 && h > 0 && w <= CANVAS_GLYPH_MAX && h <= CANVAS_GLYPH_MAX;
    if (g != NULL && g->kept) {
        return g;
    }
    if (g == NULL || !fits) {
        a->refused++;
        return NULL;
    }
    *g = (struct canvas_glyph){.font = SHAPES, .cp = key, .px_64ths = key2, .w = (uint16_t)w, .h = (uint16_t)h};
    if (!room_for(a, w, h, &g->at_x, &g->at_y)) {
        a->refused++;
        return NULL;
    }
    for (int32_t row = 0; row < h; row++) {
        memcpy(a->coverage + (size_t)(g->at_y + row) * (size_t)a->side + g->at_x, coverage + row * w, (size_t)w);
    }
    note_rows(a, g->at_y, g->at_y + h);
    g->kept = true, a->count++;
    return g;
}
