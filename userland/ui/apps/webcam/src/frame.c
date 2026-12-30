/* frame — see frame.h. */
#include "frame.h"

#include <stdio.h>

static uint32_t clamp8(int32_t v) {
    return v < 0 ? 0u : (v > 255 ? 255u : (uint32_t)v);
}

/* One pixel from its luma and the pair's chroma: BT.601, limited range, in 10-bit fixed point. */
static uint32_t pixel_of(int32_t y, int32_t u, int32_t v) {
    int32_t c = 1192 * (y - 16), d = u - 128, e = v - 128;
    uint32_t r = clamp8((c + 1634 * e + 512) >> 10), g = clamp8((c - 401 * d - 832 * e + 512) >> 10),
             b = clamp8((c + 2066 * d + 512) >> 10);
    return 0xff000000u | (r << 16) | (g << 8) | b;
}

bool frame_from_yuy2(const uint8_t *yuy2, size_t bytes, uint32_t width, uint32_t height, uint32_t *px) {
    size_t pairs = (size_t)(width / 2u) * height;
    if (width == 0 || height == 0 || (width & 1u) != 0 || bytes / 4u < pairs) {
        return false;
    }
    for (size_t i = 0; i < pairs; i++) {
        const uint8_t *p = yuy2 + 4u * i;
        px[2u * i] = pixel_of(p[0], p[1], p[3]);
        px[2u * i + 1u] = pixel_of(p[2], p[1], p[3]);
    }
    return true;
}

/* JPEG's own range (JFIF): luma and chroma both use all 256 levels. */
static uint32_t pixel_of_full(int32_t y, int32_t cb, int32_t cr) {
    int32_t d = cb - 128, e = cr - 128;
    uint32_t r = clamp8(y + ((1436 * e + 512) >> 10)), g = clamp8(y - ((352 * d + 731 * e + 512) >> 10)),
             b = clamp8(y + ((1815 * d + 512) >> 10));
    return 0xff000000u | (r << 16) | (g << 8) | b;
}

/* One row of `w` pixels from a row of luma and the row of chroma that serves
 * it, a sample every `step` (16.16 fixed point). `half` is whether a chroma
 * pair serves two luma samples across. No division in here: it runs once
 * for every pixel of every picture, and a division a pixel made a 640 x 360
 * picture cost 29 ms (2026-12-30). */
static void row_from_planes(const uint8_t *luma, const uint8_t *chroma, uint32_t w, uint32_t step, bool half, uint32_t *px) {
    for (uint32_t x = 0, place = 0; x < w; x++, place += step) {
        uint32_t at = place >> 16;
        const uint8_t *c = chroma + (half ? at & ~1u : 2u * at);
        px[x] = pixel_of_full(luma[at], c[0], c[1]);
    }
}

bool frame_from_planes(const struct frame_planes *p, uint32_t out_w, uint32_t out_h, uint32_t *px) {
    bool across_ok = p->chroma_across == 1u || p->chroma_across == 2u, down_ok = p->chroma_down == 1u || p->chroma_down == 2u;
    uint32_t across, down;
    if (out_w == 0 || out_h == 0 || out_w > p->width || out_h > p->height || p->width > 32767u || p->height > 32767u || !across_ok ||
        !down_ok || p->luma == NULL || p->chroma == NULL) {
        return false;
    }
    across = (p->width << 16) / out_w, down = (p->height << 16) / out_h;
    for (uint32_t y = 0, place = 0; y < out_h; y++, place += down) {
        uint32_t row = place >> 16;
        row_from_planes(p->luma + (size_t)row * p->luma_stride, p->chroma + (size_t)(row >> (p->chroma_down - 1u)) * p->chroma_stride,
                        out_w, across, p->chroma_across == 2u, px + (size_t)y * out_w);
    }
    return true;
}

uint32_t frame_halvings_for(uint32_t picture_w, uint32_t picture_h, uint32_t space_w, uint32_t space_h) {
    uint32_t halvings = 0;
    while (halvings < 3u && space_w != 0 && space_h != 0 && picture_w >> (halvings + 1u) >= space_w &&
           picture_h >> (halvings + 1u) >= space_h) {
        halvings++;
    }
    return halvings;
}

struct canvas_rect frame_fit(int32_t picture_w, int32_t picture_h, struct canvas_rect space) {
    int64_t w = space.w, h = space.h;
    if (picture_w <= 0 || picture_h <= 0 || space.w <= 0 || space.h <= 0) {
        return (struct canvas_rect){space.x, space.y, 0, 0};
    }
    if ((int64_t)picture_w * space.h <= (int64_t)picture_h * space.w) {
        w = (int64_t)picture_w * space.h / picture_h; /* the height binds */
    } else {
        h = (int64_t)picture_h * space.w / picture_w; /* the width binds */
    }
    return (struct canvas_rect){space.x + (space.w - (int32_t)w) / 2, space.y + (space.h - (int32_t)h) / 2, (int32_t)w, (int32_t)h};
}

/* The camera's mode of that size and format, or NULL. */
static const struct frame_mode *mode_of(const struct frame_mode *offered, uint32_t count, uint32_t format, uint32_t w, uint32_t h) {
    for (uint32_t i = 0; i < count; i++) {
        if (offered[i].format == format && offered[i].width == w && offered[i].height == h) {
            return &offered[i];
        }
    }
    return NULL;
}

uint32_t frame_choices(const struct frame_mode *offered, uint32_t count, struct frame_mode out[FRAME_CHOICES]) {
    static const uint32_t sizes[FRAME_CHOICES][2] = {{640, 480}, {1280, 720}, {1920, 1080}};
    uint32_t n = 0;
    for (uint32_t i = 0; i < FRAME_CHOICES; i++) {
        const struct frame_mode *raw = mode_of(offered, count, FRAME_YUY2, sizes[i][0], sizes[i][1]);
        const struct frame_mode *jpeg = mode_of(offered, count, FRAME_MJPEG, sizes[i][0], sizes[i][1]);
        const struct frame_mode *best = raw != NULL && (raw->fps >= 25u || jpeg == NULL) ? raw : jpeg;
        if (best != NULL) {
            out[n++] = *best;
        }
    }
    return n;
}

bool frame_largest_jpeg(const struct frame_mode *offered, uint32_t count, struct frame_mode *out) {
    const struct frame_mode *best = NULL;
    for (uint32_t i = 0; i < count; i++) {
        const struct frame_mode *m = &offered[i];
        if (m->format == FRAME_MJPEG && (best == NULL || (uint64_t)m->width * m->height > (uint64_t)best->width * best->height)) {
            best = m;
        }
    }
    if (best != NULL) {
        *out = *best;
    }
    return best != NULL;
}

void frame_photo_name(const struct tm *when, char out[FRAME_NAME]) {
    snprintf(out, FRAME_NAME, "webcam-%04d%02d%02d-%02d%02d%02d.jpg", (when->tm_year + 1900) % 10000, (when->tm_mon + 1) % 100,
             when->tm_mday % 100, when->tm_hour % 100, when->tm_min % 100, when->tm_sec % 100);
}
