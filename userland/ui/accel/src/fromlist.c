#include "fromlist.h"

#include <math.h>

#include "effects.h"

uint32_t accel_straight(canvas_color c) {
    uint32_t a = c >> 24, out = a << 24;
    for (uint32_t shift = 0; a != 0u && shift < 24u; shift += 8u) {
        uint32_t channel = ((c >> shift & 0xffu) * 255u + a / 2u) / a;
        out |= (channel > 255u ? 255u : channel) << shift;
    }
    return out;
}

static struct accel_rect placed(const struct accel_from *how, struct canvas_rect r) {
    return (struct accel_rect){how->x + (float)r.x, how->y + (float)r.y, (float)r.w, (float)r.h};
}

/* The canvas cuts a radius to half the shorter side; so does this. */
static float radius_of(const struct canvas_item *item) {
    int32_t shorter = item->rect.w < item->rect.h ? item->rect.w : item->rect.h;
    int32_t radius = item->value < 0 ? 0 : item->value;
    return (float)(radius > shorter / 2 ? shorter / 2 : radius);
}

/* One glyph at the pen, as a quad over its box in the atlas. */
static void glyph_at(struct accel_list *out, struct accel_from *how, const struct canvas_item *item, uint32_t cp,
                     float pen) {
    float whole = floorf(pen), side = (float)how->atlas->side;
    const struct canvas_glyph *g = canvas_atlas_glyph(how->atlas, (uint32_t)item->value, how->fonts[item->value], cp,
                                                      item->px, pen - whole);
    if (g == NULL) {
        how->left_out++;
        return;
    }
    if (!g->empty) {
        accel_glyph(out,
                    (struct accel_rect){how->x + whole + (float)g->x0, how->y + (float)item->rect.y + (float)g->y0,
                                        (float)g->w, (float)g->h},
                    how->atlas_texture,
                    (struct accel_rect){(float)g->at_x / side, (float)g->at_y / side, (float)g->w / side,
                                        (float)g->h / side},
                    accel_straight(item->color));
    }
}

/* An item's words, a glyph a quad, the pen moved as the canvas moves it: by the font, or by the item's pitch. */
static void words(struct accel_list *out, const struct canvas_list *in, struct accel_from *how,
                  const struct canvas_item *item) {
    const char *at = in->words + item->text_at;
    size_t left = item->text_bytes;
    float pen = (float)item->rect.x;
    uint32_t cp;
    bool sound = item->text_at <= in->words_used && item->text_bytes <= in->words_used - item->text_at &&
                 item->value >= 0 && (uint32_t)item->value < how->font_count && how->fonts[item->value] != NULL;
    if (!sound) {
        return;
    }
    cp = canvas_utf8_next(&at, &left);
    while (cp != 0) {
        uint32_t next = canvas_utf8_next(&at, &left);
        glyph_at(out, how, item, cp, pen);
        pen += item->rect.w > 0 ? (float)item->rect.w
                                : canvas_glyph_advance(how->fonts[item->value], item->px, cp, next);
        cp = next;
    }
}

/* A triangle's box in whole pixels, and its corners from the box's corner. False for one that is not
 * a number, or larger than a kept shape may be. */
static bool boxed(const struct canvas_item *item, struct canvas_rect *box, float in_box[6]) {
    float x0 = item->points[0], y0 = item->points[1], x1 = x0, y1 = y0;
    for (uint32_t k = 0; k < 6u; k += 2u) {
        float x = item->points[k], y = item->points[k + 1u];
        if (!(x > -1e6f && x < 1e6f && y > -1e6f && y < 1e6f)) {
            return false;
        }
        x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
    }
    *box = (struct canvas_rect){(int32_t)floorf(x0), (int32_t)floorf(y0), (int32_t)ceilf(x1) - (int32_t)floorf(x0),
                                (int32_t)ceilf(y1) - (int32_t)floorf(y0)};
    for (uint32_t k = 0; k < 6u; k += 2u) {
        in_box[k] = item->points[k] - (float)box->x, in_box[k + 1u] = item->points[k + 1u] - (float)box->y;
    }
    return box->w > 0 && box->h > 0 && box->w <= CANVAS_GLYPH_MAX && box->h <= CANVAS_GLYPH_MAX;
}

/* What a triangle is, hashed: its corners from its box's corner, to a 64th of a pixel. */
static uint32_t shape_key(const float in_box[6], uint16_t *key2) {
    uint32_t h = 2166136261u;
    for (uint32_t k = 0; k < 6u; k++) {
        h = (h ^ (uint32_t)(int32_t)(in_box[k] * 64.0f)) * 16777619u;
    }
    *key2 = (uint16_t)(h >> 16 ^ h);
    return h;
}

/* The triangle's coverage as the canvas draws it, white on nothing, its alpha taken. */
static void rasterised(const float in_box[6], struct canvas_rect box, uint8_t *coverage) {
    static uint32_t px[CANVAS_GLYPH_MAX * CANVAS_GLYPH_MAX];
    struct canvas c = {px, box.w, box.h, box.w};
    canvas_fill(&c, (struct canvas_rect){0, 0, box.w, box.h}, 0);
    canvas_triangle(&c, in_box, 0xffffffffu);
    for (int32_t i = 0; i < box.w * box.h; i++) {
        coverage[i] = (uint8_t)(px[i] >> 24);
    }
}

/* A triangle: the renderer has no quad for one, so its coverage is rasterised once (as the canvas
 * draws it), kept in the atlas beside the glyphs, and drawn as a glyph is. */
static void triangle(struct accel_list *out, struct accel_from *how, const struct canvas_item *item) {
    static uint8_t coverage[CANVAS_GLYPH_MAX * CANVAS_GLYPH_MAX];
    struct canvas_rect box;
    float in_box[6], side = (float)how->atlas->side;
    const struct canvas_glyph *g = NULL;
    uint16_t key2 = 0;
    uint32_t key;
    if (boxed(item, &box, in_box)) {
        key = shape_key(in_box, &key2);
        if (!canvas_atlas_has_shape(how->atlas, key, key2)) {
            rasterised(in_box, box, coverage);
        }
        g = canvas_atlas_shape(how->atlas, key, key2, box.w, box.h, coverage);
    }
    if (g == NULL) {
        how->left_out++;
        return;
    }
    accel_glyph(out, (struct accel_rect){how->x + (float)box.x, how->y + (float)box.y, (float)g->w, (float)g->h},
                how->atlas_texture,
                (struct accel_rect){(float)g->at_x / side, (float)g->at_y / side, (float)g->w / side, (float)g->h / side},
                accel_straight(item->color));
}

/* The list's clip for one item: the clip the list had when the conversion began, cut further to the
 * item's own where it has one. */
static void clip_for(struct accel_list *out, const struct accel_from *how, const struct canvas_item *item,
                     const int32_t outer[4]) {
    int64_t x0 = outer[0], y0 = outer[1], x1 = x0 + outer[2], y1 = y0 + outer[3];
    if (item->clip.w > 0 && item->clip.h > 0) {
        int64_t cx = (int64_t)how->x + item->clip.x, cy = (int64_t)how->y + item->clip.y;
        x0 = cx > x0 ? cx : x0, y0 = cy > y0 ? cy : y0;
        x1 = cx + item->clip.w < x1 ? cx + item->clip.w : x1, y1 = cy + item->clip.h < y1 ? cy + item->clip.h : y1;
    }
    accel_clip(out, (int32_t)x0, (int32_t)y0, x1 > x0 ? (int32_t)(x1 - x0) : 0, y1 > y0 ? (int32_t)(y1 - y0) : 0);
}

/* The window's own pixels where the item says, from the window's picture: the part of the item that
 * lies in the picture. */
static void own_pixels(struct accel_list *out, const struct accel_from *how, const struct canvas_item *item) {
    const struct canvas whole = {NULL, how->pixels_w, how->pixels_h, 0};
    struct canvas_rect r = canvas_clip(&whole, item->rect);
    if (how->pixels != 0u && r.w > 0 && r.h > 0) {
        struct accel_rect uv = {(float)r.x / (float)how->pixels_w, (float)r.y / (float)how->pixels_h,
                                (float)r.w / (float)how->pixels_w, (float)r.h / (float)how->pixels_h};
        accel_picture_opaque(out, placed(how, r), how->pixels, uv, 0.0f);
    }
}

void accel_from_list(struct accel_list *out, const struct canvas_list *in, struct accel_from *how) {
    const int32_t outer[4] = {out->clip_x, out->clip_y, out->clip_w, out->clip_h};
    for (uint32_t i = 0; i < in->count; i++) {
        const struct canvas_item *item = &in->items[i];
        clip_for(out, how, item, outer);
        switch (item->kind) {
        case CANVAS_ITEM_FILL:
        case CANVAS_ITEM_FILL_OVER:
            accel_fill(out, placed(how, item->rect), accel_straight(item->color));
            break;
        case CANVAS_ITEM_ROUND_RECT:
            accel_round(out, placed(how, item->rect), radius_of(item), accel_straight(item->color));
            break;
        case CANVAS_ITEM_TEXT:
            words(out, in, how, item);
            break;
        case CANVAS_ITEM_TRIANGLE:
            triangle(out, how, item);
            break;
        case CANVAS_ITEM_PIXELS:
            own_pixels(out, how, item);
            break;
        default: /* a kind this reader does not know: skipped */
            break;
        }
    }
    accel_clip(out, outer[0], outer[1], outer[2], outer[3]);
}
