/* layers — see layers.h. */
#include "layers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What one channel's mixing needs of the two pixels: the source's alpha, the lower one's, the result's, the mode. */
struct mix {
    uint32_t sa, ab, ao, blend;
};

uint32_t layer_alpha_at(uint32_t alpha, uint32_t opacity) {
    return (alpha * opacity + 50u) / 100u;
}

/* One channel as the mode makes it of the lower colour and the source's. */
static uint32_t blended(uint32_t below, uint32_t src, uint32_t blend) {
    uint32_t product = canvas_div255(below * src);
    switch (blend) {
    case BLEND_MULTIPLY: return product;
    case BLEND_SCREEN: return below + src - product;
    default: return src;
    }
}

/* One channel of the result: the blended colour where the lower pixel is,
 * the source's own where it is not, over the lower colour. */
static uint32_t mixed_channel(uint32_t below, uint32_t src, const struct mix *m) {
    uint32_t wanted = canvas_div255((255u - m->ab) * src + m->ab * blended(below, src, m->blend));
    uint32_t sum = m->sa * wanted * 255u + (255u - m->sa) * m->ab * below;
    uint32_t by = m->ao * 255u;
    return (sum + by / 2u) / by;
}

uint32_t layer_mix(uint32_t below, uint32_t src, uint32_t alpha, uint32_t blend) {
    struct mix m = {.sa = alpha > 255u ? 255u : alpha, .ab = below >> 24, .blend = blend};
    uint32_t out;
    m.ao = m.sa + canvas_div255(m.ab * (255u - m.sa));
    if (m.ao == 0) {
        return 0;
    }
    out = m.ao << 24;
    for (unsigned shift = 0; shift < 24u; shift += 8u) {
        out |= mixed_channel((below >> shift) & 0xffu, (src >> shift) & 0xffu, &m) << shift;
    }
    return out;
}

uint32_t layer_straight(uint32_t premultiplied) {
    uint32_t alpha = premultiplied >> 24, out = alpha << 24;
    for (unsigned shift = 0; alpha != 0 && shift < 24u; shift += 8u) {
        uint32_t colour = (((premultiplied >> shift) & 0xffu) * 255u + alpha / 2u) / alpha;
        out |= (colour > 255u ? 255u : colour) << shift;
    }
    return out;
}

const char *layer_blend_name(uint32_t blend) {
    static const char *const names[BLENDS] = {"Normal", "Multiply", "Screen"};
    return blend < BLENDS ? names[blend] : "";
}

bool doc_size_allowed(int32_t width, int32_t height, uint32_t layers) {
    uint64_t pixels = (uint64_t)(width > 0 ? width : 0) * (uint64_t)(height > 0 ? height : 0);
    return pixels != 0 && width <= DOC_SIDE_MAX && height <= DOC_SIDE_MAX && pixels <= DOC_PIXELS_MAX &&
           layers <= DOC_LAYERS_MAX && pixels * layers <= DOC_TOTAL_PIXELS_MAX;
}

size_t doc_pixels(const struct document *d) {
    return (size_t)d->width * (size_t)d->height;
}

bool doc_begin(struct document *d, int32_t width, int32_t height) {
    memset(d, 0, sizeof *d);
    if (!doc_size_allowed(width, height, 1)) {
        return false;
    }
    d->width = width, d->height = height;
    return true;
}

bool doc_insert(struct document *d, uint32_t at, const char *name, uint32_t *px) {
    struct layer *l = &d->layer[at < DOC_LAYERS_MAX ? at : 0];
    bool fits = at <= d->count && doc_size_allowed(d->width, d->height, d->count + 1u);
    if (fits && px == NULL) {
        px = calloc(doc_pixels(d), sizeof *px);
    }
    if (!fits || px == NULL) {
        free(px);
        return false;
    }
    memmove(l + 1, l, (d->count - at) * sizeof *l);
    *l = (struct layer){.px = px, .opacity = LAYER_OPAQUE, .blend = BLEND_NORMAL, .visible = true};
    snprintf(l->name, sizeof l->name, "%s", name);
    d->count++, d->active = at;
    return true;
}

bool doc_add(struct document *d, const char *name) {
    return doc_insert(d, d->count == 0 ? 0 : d->active + 1u, name, NULL);
}

/* A layer's pixels as a buffer of their own; NULL with no memory. */
static uint32_t *copied_pixels(const struct document *d, const uint32_t *px) {
    uint32_t *copy = malloc(doc_pixels(d) * sizeof *copy);
    if (copy != NULL) {
        memcpy(copy, px, doc_pixels(d) * sizeof *copy);
    }
    return copy;
}

bool doc_duplicate(struct document *d) {
    struct layer from;
    char name[LAYER_NAME];
    if (d->count == 0) {
        return false;
    }
    from = d->layer[d->active];
    snprintf(name, sizeof name, "%.*s copy", (int)(LAYER_NAME - 6u), from.name);
    if (!doc_insert(d, d->active + 1u, name, copied_pixels(d, from.px))) {
        return false;
    }
    d->layer[d->active].opacity = from.opacity, d->layer[d->active].blend = from.blend;
    d->layer[d->active].visible = from.visible;
    return true;
}

bool doc_delete(struct document *d) {
    struct layer *l = &d->layer[d->active];
    if (d->count <= 1u) {
        return false;
    }
    free(l->px);
    memmove(l, l + 1, (d->count - d->active - 1u) * sizeof *l);
    d->count--;
    d->layer[d->count] = (struct layer){0};
    d->active = d->active > 0 ? d->active - 1u : 0;
    return true;
}

/* The active layer and the one at `other` change places; the active one is followed. */
static void swap_active_with(struct document *d, uint32_t other) {
    struct layer held = d->layer[d->active];
    d->layer[d->active] = d->layer[other];
    d->layer[other] = held;
    d->active = other;
}

bool doc_raise(struct document *d) {
    if (d->active + 1u >= d->count) {
        return false;
    }
    swap_active_with(d, d->active + 1u);
    return true;
}

bool doc_lower(struct document *d) {
    if (d->count == 0 || d->active == 0) {
        return false;
    }
    swap_active_with(d, d->active - 1u);
    return true;
}

/* `n` pixels of a layer put on `out` with the layer's opacity in its mode. */
static void mix_run(uint32_t *out, const struct layer *l, const uint32_t *px, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint32_t alpha = layer_alpha_at(px[i] >> 24, l->opacity);
        if (alpha != 0) {
            out[i] = layer_mix(out[i], px[i], alpha, l->blend);
        }
    }
}

bool doc_merge_down(struct document *d) {
    if (d->count == 0 || d->active == 0) {
        return false;
    }
    mix_run(d->layer[d->active - 1u].px, &d->layer[d->active], d->layer[d->active].px, doc_pixels(d));
    return doc_delete(d);
}

struct canvas_rect doc_clip(int32_t width, int32_t height, struct canvas_rect r) {
    int64_t x0 = r.x > 0 ? r.x : 0, y0 = r.y > 0 ? r.y : 0;
    int64_t x1 = (int64_t)r.x + r.w < width ? (int64_t)r.x + r.w : width;
    int64_t y1 = (int64_t)r.y + r.h < height ? (int64_t)r.y + r.h : height;
    if (r.w <= 0 || r.h <= 0 || x1 <= x0 || y1 <= y0) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){(int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
}

void doc_composite(const struct document *d, struct canvas_rect r, uint32_t *out) {
    r = doc_clip(d->width, d->height, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        size_t from = (size_t)y * (size_t)d->width + (size_t)r.x;
        memset(out + from, 0, (size_t)r.w * sizeof *out);
        for (uint32_t i = 0; i < d->count; i++) {
            if (d->layer[i].visible) {
                mix_run(out + from, &d->layer[i], d->layer[i].px + from, (size_t)r.w);
            }
        }
    }
}

bool doc_flatten(struct document *d) {
    uint32_t *seen = d->count != 0 ? malloc(doc_pixels(d) * sizeof *seen) : NULL;
    int32_t width = d->width, height = d->height;
    if (seen == NULL) {
        return false;
    }
    doc_composite(d, (struct canvas_rect){0, 0, width, height}, seen);
    doc_end(d);
    (void)doc_begin(d, width, height);
    return doc_insert(d, 0, "Background", seen);
}

bool doc_copy(struct document *to, const struct document *from) {
    *to = *from;
    for (uint32_t i = 0; i < from->count; i++) {
        to->layer[i].px = NULL;
    }
    for (uint32_t i = 0; i < from->count; i++) {
        to->layer[i].px = copied_pixels(from, from->layer[i].px);
        if (to->layer[i].px == NULL) {
            doc_end(to);
            return false;
        }
    }
    return true;
}

void doc_end(struct document *d) {
    for (uint32_t i = 0; i < d->count && i < DOC_LAYERS_MAX; i++) {
        free(d->layer[i].px);
    }
    memset(d, 0, sizeof *d);
}
