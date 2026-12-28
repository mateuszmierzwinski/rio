#include "fromlist.h"

#include <math.h>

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

/* An item's words, a glyph a quad, the pen moved as the canvas moves it. */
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
        pen += canvas_glyph_advance(how->fonts[item->value], item->px, cp, next);
        cp = next;
    }
}

void accel_from_list(struct accel_list *out, const struct canvas_list *in, struct accel_from *how) {
    for (uint32_t i = 0; i < in->count; i++) {
        const struct canvas_item *item = &in->items[i];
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
            how->left_out++;
            break;
        default: /* a kind this reader does not know: skipped */
            break;
        }
    }
}
