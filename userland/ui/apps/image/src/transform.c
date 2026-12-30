/* transform — see transform.h. */
#include "transform.h"

#include <stdlib.h>
#include <string.h>

#include "tools.h"

/* A picture read from. */
struct source {
    const uint32_t *px;
    int32_t width, height;
};

/* Where a new pixel falls along one side of the old picture: the pixel before, the one after, and 256ths between. */
struct tap {
    int32_t at, next;
    uint32_t part;
};

void transform_size(const struct transform *t, int32_t *width, int32_t *height) {
    int32_t was_width = *width;
    if (t->kind != TRANSFORM_TURN) {
        *width = t->width, *height = t->height;
    } else if (t->turn != TURN_HALF) {
        *width = *height, *height = was_width;
    }
}

/* The old picture's pixel that a turn brings to (x, y) of the new one. */
static uint32_t turned_pixel(const struct source *s, enum transform_turn turn, int32_t x, int32_t y) {
    switch (turn) {
    case TURN_RIGHT: return s->px[(size_t)(s->height - 1 - x) * (size_t)s->width + (size_t)y];
    case TURN_LEFT: return s->px[(size_t)x * (size_t)s->width + (size_t)(s->width - 1 - y)];
    default: return s->px[(size_t)(s->height - 1 - y) * (size_t)s->width + (size_t)(s->width - 1 - x)];
    }
}

static struct tap tap_of(int32_t i, int32_t from, int32_t to) {
    int64_t at = ((2 * (int64_t)i + 1) * from * 256) / (2 * (int64_t)to) - 128, last = ((int64_t)from - 1) * 256;
    struct tap tap;
    at = at < 0 ? 0 : at > last ? last : at;
    tap.at = (int32_t)(at >> 8), tap.part = (uint32_t)(at & 255);
    tap.next = tap.at + 1 < from ? tap.at + 1 : tap.at;
    return tap;
}

/* Four pixels as one, each weighed by `weight` (65536 in all) and its colour by its alpha as well. */
static uint32_t weighed(const uint32_t pixel[4], const uint32_t weight[4]) {
    uint64_t alpha = 0, colour[3] = {0, 0, 0};
    uint32_t out;
    for (int k = 0; k < 4; k++) {
        uint64_t share = (uint64_t)weight[k] * (pixel[k] >> 24);
        alpha += share;
        for (unsigned c = 0; c < 3u; c++) {
            colour[c] += share * ((pixel[k] >> (8u * c)) & 0xffu);
        }
    }
    out = (uint32_t)((alpha + 32768u) >> 16) << 24;
    for (unsigned c = 0; out != 0 && c < 3u; c++) {
        out |= (uint32_t)((colour[c] + alpha / 2u) / alpha) << (8u * c);
    }
    return out;
}

/* The old picture between four of its pixels. */
static uint32_t smooth_pixel(const struct source *s, struct tap x, struct tap y) {
    const uint32_t *upper = s->px + (size_t)y.at * (size_t)s->width, *lower = s->px + (size_t)y.next * (size_t)s->width;
    uint32_t pixel[4] = {upper[x.at], upper[x.next], lower[x.at], lower[x.next]};
    uint32_t weight[4] = {(256u - x.part) * (256u - y.part), x.part * (256u - y.part), (256u - x.part) * y.part,
                          x.part * y.part};
    return weighed(pixel, weight);
}

/* The old picture's pixel for (x, y) of one scaled to the transform's size. */
static uint32_t scaled_pixel(const struct source *s, const struct transform *t, int32_t x, int32_t y) {
    if (t->smooth) {
        return smooth_pixel(s, tap_of(x, s->width, t->width), tap_of(y, s->height, t->height));
    }
    return s->px[(size_t)(((2 * (int64_t)y + 1) * s->height) / (2 * (int64_t)t->height)) * (size_t)s->width +
                 (size_t)(((2 * (int64_t)x + 1) * s->width) / (2 * (int64_t)t->width))];
}

/* Every pixel of a turned or scaled picture, `width` wide, asked of the old one. */
static void fill_from(uint32_t *made, int32_t width, int32_t height, const struct source *s, const struct transform *t) {
    for (int32_t y = 0; y < height; y++) {
        for (int32_t x = 0; x < width; x++) {
            made[(size_t)y * (size_t)width + (size_t)x] =
                t->kind == TRANSFORM_TURN ? turned_pixel(s, t->turn, x, y) : scaled_pixel(s, t, x, y);
        }
    }
}

uint32_t *transform_made(const uint32_t *px, int32_t width, int32_t height, const struct transform *t) {
    struct source s = {px, width, height};
    int32_t new_width = width, new_height = height;
    uint32_t *made;
    transform_size(t, &new_width, &new_height);
    if (width <= 0 || height <= 0 || new_width <= 0 || new_height <= 0) {
        return NULL;
    }
    made = calloc((size_t)new_width * (size_t)new_height, sizeof *made);
    if (made != NULL && t->kind == TRANSFORM_RESIZE) {
        tools_put(made, new_width, new_height, px, (struct canvas_rect){t->x, t->y, width, height});
    } else if (made != NULL) {
        fill_from(made, new_width, new_height, &s, t);
    }
    return made;
}

static void swap_pixels(uint32_t *a, uint32_t *b) {
    uint32_t held = *a;
    *a = *b, *b = held;
}

void transform_flip(uint32_t *px, int32_t width, int32_t height, bool upside_down) {
    int32_t columns = upside_down ? width : width / 2, rows = upside_down ? height / 2 : height;
    for (int32_t y = 0; y < rows; y++) {
        for (int32_t x = 0; x < columns; x++) {
            int32_t other_x = upside_down ? x : width - 1 - x, other_y = upside_down ? height - 1 - y : y;
            swap_pixels(&px[(size_t)y * (size_t)width + (size_t)x], &px[(size_t)other_y * (size_t)width + (size_t)other_x]);
        }
    }
}

bool transform_document(struct document *d, const struct transform *t) {
    uint32_t *made[DOC_LAYERS_MAX] = {0};
    int32_t width = d->width, height = d->height;
    bool all;
    transform_size(t, &width, &height);
    all = doc_size_allowed(width, height, d->count);
    for (uint32_t i = 0; all && i < d->count; i++) {
        made[i] = transform_made(d->layer[i].px, d->width, d->height, t);
        all = made[i] != NULL;
    }
    for (uint32_t i = 0; i < d->count; i++) {
        free(all ? d->layer[i].px : made[i]);
        d->layer[i].px = all ? made[i] : d->layer[i].px;
    }
    if (all) {
        d->width = width, d->height = height;
    }
    return all;
}

void transform_flip_document(struct document *d, bool upside_down) {
    for (uint32_t i = 0; i < d->count; i++) {
        transform_flip(d->layer[i].px, d->width, d->height, upside_down);
    }
}
