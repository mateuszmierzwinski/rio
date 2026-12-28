#include "list.h"
#include "effects.h"

/* c moved toward `to` by n / 256 (n 0..256). Shifts, not divides: six
 * divides a pixel made frosting a 600 x 400 window 19 ms on the U74. */
static int32_t toward(int32_t c, int32_t to, int32_t n) {
    return c + (((to - c) * n) >> 8);
}

/* 0..255 as 0..256, so that 255 reaches the target exactly. */
static int32_t as_256(int32_t n) {
    return n + (n >> 7);
}

/* Toward the pixel's grey by `grey` / 255, then toward white (its own alpha,
 * premultiplied) by `whiten` / 255. Both stay within 0..alpha, so the result is
 * a valid premultiplied pixel. */
static uint32_t frost_one(uint32_t p, int32_t whiten, int32_t grey) {
    int32_t a = (int32_t)(p >> 24), r = (int32_t)(p >> 16 & 0xffu), g = (int32_t)(p >> 8 & 0xffu);
    int32_t b = (int32_t)(p & 0xffu), luma = (r * 77 + g * 150 + b * 29) >> 8;
    r = toward(toward(r, luma, grey), a, whiten);
    g = toward(toward(g, luma, grey), a, whiten);
    b = toward(toward(b, luma, grey), a, whiten);
    return (uint32_t)a << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

void canvas_frost(struct canvas *c, struct canvas_rect r, uint8_t whiten, uint8_t grey) {
    if (canvas_say_cannot(c)) {
        return;
    }
    r = canvas_clip(c, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        uint32_t *row = c->px + (int64_t)y * c->stride + r.x;
        for (int32_t x = 0; x < r.w; x++) {
            row[x] = frost_one(row[x], as_256(whiten), as_256(grey));
        }
    }
}

/* The patch's size: `long_side` on the window's longer side, the other in
 * proportion, at least 1. */
static void patch_size(struct canvas_rect window, int32_t long_side, int32_t *w, int32_t *h) {
    if (window.w >= window.h) {
        *w = long_side, *h = (int32_t)((int64_t)long_side * window.h / window.w);
    } else {
        *h = long_side, *w = (int32_t)((int64_t)long_side * window.w / window.h);
    }
    *w = *w < 1 ? 1 : *w, *h = *h < 1 ? 1 : *h;
}

struct canvas_rect canvas_glass_cut(struct canvas_rect window, const struct canvas_glass *g) {
    int32_t long_side = g->patch < 1 ? 1 : g->patch > CANVAS_GLASS_PATCH_MAX ? CANVAS_GLASS_PATCH_MAX : g->patch;
    int32_t w, h;
    if (window.w <= 0 || window.h <= 0) {
        return (struct canvas_rect){window.x, window.y, 0, 0};
    }
    patch_size(window, long_side, &w, &h);
    return (struct canvas_rect){window.x + (window.w - w) / 2, window.y + (window.h - h) / 2, w, h};
}

int canvas_glass_finish(struct canvas *patch, struct canvas_rect window, const struct canvas_glass *g) {
    if (canvas_say_cannot(patch)) {
        return 0;
    }
    int32_t long_side = patch->width > patch->height ? patch->width : patch->height;
    int32_t window_long = window.w > window.h ? window.w : window.h;
    int32_t radius = window_long > 0 ? (int32_t)((int64_t)g->blur * long_side / window_long) : 1;
    if (canvas_blur(patch, (struct canvas_rect){0, 0, patch->width, patch->height}, radius < 1 ? 1 : radius, 3) != 0) {
        return -1;
    }
    canvas_frost(patch, (struct canvas_rect){0, 0, patch->width, patch->height}, g->whiten, g->grey);
    return 0;
}

int canvas_glass_patch(const struct canvas *below, struct canvas_rect window, const struct canvas_glass *g,
                       struct canvas *patch) {
    struct canvas_rect cut = canvas_glass_cut(window, g);
    if (cut.w == 0) {
        return -1;
    }
    patch->width = cut.w, patch->height = cut.h, patch->stride = cut.w;
    canvas_scale(patch, (struct canvas_rect){0, 0, cut.w, cut.h}, below, cut);
    return canvas_glass_finish(patch, window, g);
}
