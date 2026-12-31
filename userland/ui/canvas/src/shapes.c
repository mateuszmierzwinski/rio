#include <math.h>
#include <stdlib.h>

#include "effects.h"
#include "list.h"

/* The colour with its components times cover / 255. */
static uint32_t covered(canvas_color color, uint32_t cover) {
    uint32_t rb = (color & 0x00ff00ffu) * cover + 0x00800080u;
    uint32_t ag = ((color >> 8) & 0x00ff00ffu) * cover + 0x00800080u;
    return (((rb + ((rb >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu) | ((ag + ((ag >> 8) & 0x00ff00ffu)) & 0xff00ff00u);
}

/* How much of pixel (px, py) lies within `radius` of the corner's centre
 * (cx, cy), 0..255: by the distance from the pixel's centre. */
static uint32_t corner_cover(int32_t px, int32_t py, float cx, float cy, float radius) {
    float d = hypotf((float)px + 0.5f - cx, (float)py + 0.5f - cy);
    float cover = radius - d + 0.5f;
    return cover <= 0.0f ? 0u : cover >= 1.0f ? 255u : (uint32_t)(cover * 255.0f + 0.5f);
}

/* The centre of the corner arc nearest (x, y), or false when (x, y) is not in a
 * corner's square. */
static bool corner_of(struct canvas_rect r, int32_t radius, int32_t x, int32_t y, float *cx, float *cy) {
    bool left = x < r.x + radius, right = x >= r.x + r.w - radius;
    bool top = y < r.y + radius, bottom = y >= r.y + r.h - radius;
    if (!(left || right) || !(top || bottom)) {
        return false;
    }
    *cx = left ? (float)(r.x + radius) : (float)(r.x + r.w - radius);
    *cy = top ? (float)(r.y + radius) : (float)(r.y + r.h - radius);
    return true;
}

static void round_row(struct canvas *c, struct canvas_rect r, struct canvas_rect clip, int32_t radius, int32_t y,
                      canvas_color color) {
    uint32_t *row = c->px + (int64_t)y * c->stride;
    for (int32_t x = clip.x; x < clip.x + clip.w; x++) {
        float cx, cy;
        uint32_t cover = corner_of(r, radius, x, y, &cx, &cy) ? corner_cover(x, y, cx, cy, (float)radius) : 255u;
        if (cover != 0) {
            row[x] = canvas_over(cover == 255u ? color : covered(color, cover), row[x]);
        }
    }
}

/* Corner pixels kept in the share inside the arc, outside it cleared. */
static void round_corner_row(struct canvas *c, struct canvas_rect r, int32_t radius, int32_t y) {
    uint32_t *row = c->px + (int64_t)y * c->stride;
    for (int32_t x = 0; x < c->width; x++) {
        float cx, cy;
        if (corner_of(r, radius, x, y, &cx, &cy)) {
            row[x] = covered(row[x], corner_cover(x, y, cx, cy, (float)radius));
        }
    }
}

void canvas_round_corners(struct canvas *c, int32_t radius) {
    if (canvas_say_cannot(c)) {
        return;
    }
    struct canvas_rect r = {0, 0, c->width, c->height};
    int32_t half = (c->width < c->height ? c->width : c->height) / 2;
    radius = radius < 0 ? 0 : radius > half ? half : radius;
    for (int32_t y = 0; y < c->height; y++) {
        if (y < radius || y >= c->height - radius) {
            round_corner_row(c, r, radius, y);
        }
    }
}

void canvas_round_bottom_left(struct canvas *c, int32_t radius) {
    int32_t least = c->width < c->height ? c->width : c->height;
    if (canvas_say_cannot(c)) {
        return;
    }
    radius = radius < 0 ? 0 : radius > least ? least : radius;
    for (int32_t y = c->height - radius; y < c->height; y++) {
        uint32_t *row = c->px + (int64_t)y * c->stride;
        for (int32_t x = 0; x < radius; x++) {
            row[x] = covered(row[x], corner_cover(x, y, (float)radius, (float)(c->height - radius), (float)radius));
        }
    }
}

void canvas_round_rect(struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color color) {
    if (canvas_say_round_rect(c, r, radius, color)) {
        return;
    }
    struct canvas_rect clip = canvas_clip(c, r);
    int32_t half = (r.w < r.h ? r.w : r.h) / 2;
    radius = radius < 0 ? 0 : radius > half ? half : radius;
    canvas_say_hush(1); /* its rows are fills of its own */
    for (int32_t y = clip.y; y < clip.y + clip.h; y++) {
        if (y >= r.y + radius && y < r.y + r.h - radius) {
            canvas_fill_over(c, (struct canvas_rect){clip.x, y, clip.w, 1}, color);
        } else {
            round_row(c, r, clip, radius, y, color);
        }
    }
    canvas_say_hush(-1);
}

/* Which side of the edge (ax, ay) -> (bx, by) the point is on, scaled. */
static float side(float ax, float ay, float bx, float by, float px, float py) {
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

/* How many of the pixel's 16 samples lie inside the triangle. */
static uint32_t triangle_samples(const float t[6], int32_t x, int32_t y, float wind) {
    uint32_t n = 0;
    for (int32_t i = 0; i < 16; i++) {
        float px = (float)x + 0.125f + 0.25f * (float)(i % 4), py = (float)y + 0.125f + 0.25f * (float)(i / 4);
        bool in = wind * side(t[0], t[1], t[2], t[3], px, py) >= 0.0f &&
                  wind * side(t[2], t[3], t[4], t[5], px, py) >= 0.0f &&
                  wind * side(t[4], t[5], t[0], t[1], px, py) >= 0.0f;
        n += in ? 1u : 0u;
    }
    return n;
}

static int32_t floor_of(float a, float b, float c) {
    return (int32_t)floorf(fminf(a, fminf(b, c)));
}

static int32_t ceil_of(float a, float b, float c) {
    return (int32_t)ceilf(fmaxf(a, fmaxf(b, c)));
}

void canvas_triangle(struct canvas *c, const float t[6], canvas_color color) {
    if (canvas_say_triangle(c, t, color)) {
        return;
    }
    float wind = side(t[0], t[1], t[2], t[3], t[4], t[5]) < 0.0f ? -1.0f : 1.0f;
    int32_t x0 = floor_of(t[0], t[2], t[4]), y0 = floor_of(t[1], t[3], t[5]);
    struct canvas_rect box = canvas_clip(c, (struct canvas_rect){x0, y0, ceil_of(t[0], t[2], t[4]) - x0,
                                                                ceil_of(t[1], t[3], t[5]) - y0});
    for (int32_t y = box.y; y < box.y + box.h; y++) {
        uint32_t *row = c->px + (int64_t)y * c->stride;
        for (int32_t x = box.x; x < box.x + box.w; x++) {
            uint32_t n = triangle_samples(t, x, y, wind);
            if (n != 0) {
                row[x] = canvas_over(n == 16u ? color : covered(color, n * 255u / 16u), row[x]);
            }
        }
    }
}

/* The corner's radius, cut to what the tab can hold. */
static float corner_of_tab(const struct canvas_tab *t) {
    float r = (float)(t->corner < 0 ? 0 : t->corner);
    r = r > (float)t->width ? (float)t->width : r;
    return r > (float)t->height ? (float)t->height : r;
}

/* One S from the tab's top to the body's: the height falls as a smoothstep
 * of x over the run from `width - corner` to `width + flare`, so the edge
 * leaves the tab's top level and lands level on the body (the concept's
 * curve: no vertical stretch, no inside corner). Here it is solved for x:
 * the smoothstep's inverse, u = 1/2 - sin(asin(1 - 2s) / 3). */
float canvas_tab_edge(const struct canvas_tab *t, float y) {
    float r = corner_of_tab(t), run = r + (float)t->flare;
    float s = t->height > 0 ? y / (float)t->height : 1.0f, u;
    s = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
    u = 0.5f - sinf(asinf(1.0f - 2.0f * s) / 3.0f);
    return (float)t->width - r + run * u;
}

bool canvas_tab_contains(const struct canvas_tab *t, int32_t width, int32_t height, int32_t x, int32_t y) {
    if (x < 0 || y < 0 || x >= width || y >= height) {
        return false;
    }
    return y >= t->height || (float)x + 0.5f < canvas_tab_edge(t, (float)y + 0.5f);
}

#define SUBROWS 4

/* Row y of the tab: each pixel kept in the share of it left of the edge,
 * averaged over SUBROWS heights within the row. */
static void cut_tab_row(struct canvas *c, const struct canvas_tab *t, int32_t y) {
    uint32_t *row = c->px + (int64_t)y * c->stride;
    float edge[SUBROWS], least = 1e9f;
    for (int32_t k = 0; k < SUBROWS; k++) {
        edge[k] = canvas_tab_edge(t, (float)y + ((float)k + 0.5f) / (float)SUBROWS);
        least = fminf(least, edge[k]);
    }
    for (int32_t x = least < 0.0f ? 0 : (int32_t)least; x < c->width; x++) {
        float share = 0.0f;
        for (int32_t k = 0; k < SUBROWS; k++) {
            share += fminf(fmaxf(edge[k] - (float)x, 0.0f), 1.0f);
        }
        row[x] = covered(row[x], (uint32_t)(share / (float)SUBROWS * 255.0f + 0.5f));
    }
}

/* One corner arc, centred at (cx, cy), cutting the square [x0, x0 + r) x
 * [y0, y0 + r): what lies outside the arc there is cleared in proportion. */
static void cut_corner(struct canvas *c, int32_t x0, int32_t y0, int32_t r, float cx, float cy) {
    struct canvas_rect sq = canvas_clip(c, (struct canvas_rect){x0, y0, r, r});
    for (int32_t y = sq.y; y < sq.y + sq.h; y++) {
        uint32_t *row = c->px + (int64_t)y * c->stride;
        for (int32_t x = sq.x; x < sq.x + sq.w; x++) {
            row[x] = covered(row[x], corner_cover(x, y, cx, cy, (float)r));
        }
    }
}

void canvas_tab_shape(struct canvas *c, const struct canvas_tab *t, int32_t radius) {
    if (canvas_say_cannot(c)) {
        return;
    }
    int32_t r = radius < 0 ? 0 : radius;
    r = r > t->width / 2 ? t->width / 2 : r;
    for (int32_t y = 0; y < t->height && y < c->height; y++) {
        cut_tab_row(c, t, y);
    }
    cut_corner(c, 0, 0, r, (float)r, (float)r); /* the tab's top left */
    cut_corner(c, c->width - radius, t->height, radius, (float)(c->width - radius),
               (float)(t->height + radius));    /* the body's top right */
    cut_corner(c, 0, c->height - radius, radius, (float)radius, (float)(c->height - radius));
    cut_corner(c, c->width - radius, c->height - radius, radius, (float)(c->width - radius),
               (float)(c->height - radius));
}

#define SHADOW_SHRINK 4

/* The shadow's shape blurred, at 1/SHADOW_SHRINK of its size, in `small`. */
static int small_shadow(struct canvas *small, struct canvas_rect r, int32_t radius, int32_t blur, canvas_color color) {
    int32_t pad = blur / SHADOW_SHRINK + 1, q = SHADOW_SHRINK;
    small->width = (r.w + q - 1) / q + 2 * pad, small->height = (r.h + q - 1) / q + 2 * pad;
    small->stride = small->width;
    small->px = calloc((size_t)small->width * (size_t)small->height, sizeof *small->px);
    if (small->px == NULL) {
        return -1;
    }
    canvas_round_rect(small, (struct canvas_rect){pad, pad, (r.w + q - 1) / q, (r.h + q - 1) / q}, radius / q, color);
    blur = (blur / 2 + q / 2) / q; /* the full-size box radius (blur / 2), at the small size */
    return canvas_blur(small, (struct canvas_rect){0, 0, small->width, small->height}, blur < 1 ? 1 : blur, 3);
}

/* The window's shape at 1/SHADOW_SHRINK, in `color`, blurred, into `small`
 * (made here, its pad round it). */
static int small_tab_shadow(struct canvas *small, int32_t w, int32_t h, const struct canvas_tab *t, int32_t radius,
                            int32_t blur, canvas_color color) {
    int32_t pad = blur / SHADOW_SHRINK + 1, q = SHADOW_SHRINK;
    struct canvas_tab st = {t->width / q, t->height / q, t->flare / q, t->corner / q};
    struct canvas shape;
    small->width = (w + q - 1) / q + 2 * pad, small->height = (h + q - 1) / q + 2 * pad;
    small->stride = small->width;
    small->px = calloc((size_t)small->width * (size_t)small->height, sizeof *small->px);
    if (small->px == NULL) {
        return -1;
    }
    shape = (struct canvas){small->px + pad * small->stride + pad, (w + q - 1) / q, (h + q - 1) / q, small->stride};
    canvas_fill(&shape, (struct canvas_rect){0, 0, shape.width, shape.height}, color);
    canvas_tab_shape(&shape, &st, radius / q);
    blur = (blur / 2 + q / 2) / q;
    return canvas_blur(small, (struct canvas_rect){0, 0, small->width, small->height}, blur < 1 ? 1 : blur, 3);
}

int canvas_tab_shadow(struct canvas *c, int32_t x, int32_t y, int32_t w, int32_t h, const struct canvas_tab *t,
                      int32_t radius, int32_t blur, canvas_color color) {
    if (canvas_say_cannot(c)) {
        return 0;
    }
    struct canvas small = {0};
    int32_t pad = blur / SHADOW_SHRINK + 1;
    int rc;
    if (w <= 0 || h <= 0 || w > (1 << 14) || h > (1 << 14)) {
        return w <= 0 || h <= 0 ? 0 : -1;
    }
    rc = small_tab_shadow(&small, w, h, t, radius, blur < 0 ? 0 : blur, color);
    if (small.px != NULL) {
        canvas_scale_over(c, (struct canvas_rect){x - pad * SHADOW_SHRINK, y - pad * SHADOW_SHRINK,
                                                  small.width * SHADOW_SHRINK, small.height * SHADOW_SHRINK},
                          &small, (struct canvas_rect){0, 0, small.width, small.height});
    }
    free(small.px);
    return rc;
}

int canvas_shadow(struct canvas *c, struct canvas_rect r, int32_t radius, int32_t blur, canvas_color color) {
    if (canvas_say_cannot(c)) {
        return 0;
    }
    struct canvas small = {0};
    int32_t pad = blur / SHADOW_SHRINK + 1;
    int rc;
    if (r.w <= 0 || r.h <= 0 || r.w > (1 << 14) || r.h > (1 << 14)) {
        return r.w <= 0 || r.h <= 0 ? 0 : -1;
    }
    rc = small_shadow(&small, r, radius, blur < 0 ? 0 : blur, color);
    if (small.px != NULL) {
        canvas_scale_over(c, (struct canvas_rect){r.x - pad * SHADOW_SHRINK, r.y - pad * SHADOW_SHRINK,
                                                  small.width * SHADOW_SHRINK, small.height * SHADOW_SHRINK},
                          &small, (struct canvas_rect){0, 0, small.width, small.height});
    }
    free(small.px);
    return rc;
}
