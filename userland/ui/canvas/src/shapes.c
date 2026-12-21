#include <math.h>
#include <stdlib.h>

#include "effects.h"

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
    struct canvas_rect r = {0, 0, c->width, c->height};
    int32_t half = (c->width < c->height ? c->width : c->height) / 2;
    radius = radius < 0 ? 0 : radius > half ? half : radius;
    for (int32_t y = 0; y < c->height; y++) {
        if (y < radius || y >= c->height - radius) {
            round_corner_row(c, r, radius, y);
        }
    }
}

void canvas_round_rect(struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color color) {
    struct canvas_rect clip = canvas_clip(c, r);
    int32_t half = (r.w < r.h ? r.w : r.h) / 2;
    radius = radius < 0 ? 0 : radius > half ? half : radius;
    for (int32_t y = clip.y; y < clip.y + clip.h; y++) {
        if (y >= r.y + radius && y < r.y + r.h - radius) {
            canvas_fill_over(c, (struct canvas_rect){clip.x, y, clip.w, 1}, color);
        } else {
            round_row(c, r, clip, radius, y, color);
        }
    }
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

int canvas_shadow(struct canvas *c, struct canvas_rect r, int32_t radius, int32_t blur, canvas_color color) {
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
