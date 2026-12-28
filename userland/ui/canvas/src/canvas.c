#include "canvas.h"
#include "list.h"

#include <string.h>

canvas_color canvas_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (uint32_t)a << 24 | canvas_div255((uint32_t)r * a) << 16 | canvas_div255((uint32_t)g * a) << 8 |
           canvas_div255((uint32_t)b * a);
}

static int32_t max32(int32_t a, int32_t b) {
    return a > b ? a : b;
}

static int32_t min64_32(int64_t a, int64_t b) {
    return (int32_t)(a < b ? a : b);
}

struct canvas_rect canvas_clip(const struct canvas *c, struct canvas_rect r) {
    int32_t x0 = max32(r.x, 0), y0 = max32(r.y, 0);
    int32_t x1 = min64_32((int64_t)r.x + (r.w > 0 ? r.w : 0), c->width);
    int32_t y1 = min64_32((int64_t)r.y + (r.h > 0 ? r.h : 0), c->height);
    if (x1 <= x0 || y1 <= y0) {
        return (struct canvas_rect){x0, y0, 0, 0};
    }
    return (struct canvas_rect){x0, y0, x1 - x0, y1 - y0};
}

uint32_t canvas_get(const struct canvas *c, int32_t x, int32_t y) {
    if (x < 0 || y < 0 || x >= c->width || y >= c->height) {
        return 0;
    }
    return c->px[(int64_t)y * c->stride + x];
}

void canvas_fill(struct canvas *c, struct canvas_rect r, canvas_color color) {
    if (canvas_say_fill(c, r, color)) {
        return;
    }
    r = canvas_clip(c, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        uint32_t *row = c->px + (int64_t)y * c->stride + r.x;
        for (int32_t x = 0; x < r.w; x++) {
            row[x] = color;
        }
    }
}

/* Each channel of dst times (255 - alpha) / 255, two channels at a time: the
 * red-blue pair and the alpha-green pair fit in one 32-bit multiply each. */
static uint32_t scale_by(uint32_t dst, uint32_t keep) {
    uint32_t rb = (dst & 0x00ff00ffu) * keep + 0x00800080u;
    uint32_t ag = ((dst >> 8) & 0x00ff00ffu) * keep + 0x00800080u;
    rb = ((rb + ((rb >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu;
    ag = (ag + ((ag >> 8) & 0x00ff00ffu)) & 0xff00ff00u;
    return rb | ag;
}

uint32_t canvas_over(uint32_t src, uint32_t dst) {
    uint32_t sa = src >> 24;
    if (sa == 255u) {
        return src;
    }
    return src + scale_by(dst, 255u - sa);
}

void canvas_fill_over(struct canvas *c, struct canvas_rect r, canvas_color color) {
    if (canvas_say_fill_over(c, r, color)) {
        return;
    }
    uint32_t keep = 255u - (color >> 24);
    if (keep == 0) {
        canvas_say_hush(1); /* said above, as a fill over */
        canvas_fill(c, r, color);
        canvas_say_hush(-1);
        return;
    }
    r = canvas_clip(c, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        uint32_t *row = c->px + (int64_t)y * c->stride + r.x;
        for (int32_t x = 0; x < r.w; x++) {
            row[x] = color + scale_by(row[x], keep);
        }
    }
}

/* The part of src's `from` that lands inside dst at (x, y), as both rects. */
static bool overlap(const struct canvas *dst, int32_t *x, int32_t *y, const struct canvas *src,
                    struct canvas_rect *from) {
    struct canvas_rect s = canvas_clip(src, *from);
    struct canvas_rect d = canvas_clip(dst, (struct canvas_rect){*x + (s.x - from->x), *y + (s.y - from->y), s.w, s.h});
    if (d.w == 0 || d.h == 0) {
        return false;
    }
    from->x = s.x + (d.x - (*x + (s.x - from->x)));
    from->y = s.y + (d.y - (*y + (s.y - from->y)));
    from->w = d.w, from->h = d.h, *x = d.x, *y = d.y;
    return true;
}

/* A clear source pixel leaves dst as it is, and is skipped: a window's
 * shadow and corners are mostly clear (measured on the board, 2026-12-21). */
static void draw_row(uint32_t *d, const uint32_t *s, int32_t n, uint32_t opacity) {
    for (int32_t i = 0; i < n; i++) {
        if (s[i] != 0) {
            d[i] = canvas_over(opacity == 255u ? s[i] : scale_by(s[i], opacity), d[i]);
        }
    }
}

/* Whether every pixel of `from` in `src` (inside it already) is opaque: such a picture laid over
 * anything is itself, which is what a list's pixels item says. */
static bool nothing_see_through(const struct canvas *src, struct canvas_rect from) {
    for (int32_t y = from.y; y < from.y + from.h; y++) {
        const uint32_t *row = src->px + (int64_t)y * src->stride + from.x;
        for (int32_t x = 0; x < from.w; x++) {
            if ((row[x] >> 24) != 255u) {
                return false;
            }
        }
    }
    return true;
}

void canvas_draw(struct canvas *dst, int32_t x, int32_t y, const struct canvas *src, struct canvas_rect from,
                 uint8_t opacity) {
    if (opacity == 0 || !overlap(dst, &x, &y, src, &from)) {
        return;
    }
    if (opacity == 255 && nothing_see_through(src, from)) {
        canvas_say_pixels(dst, (struct canvas_rect){x, y, from.w, from.h}); /* a picture laid in as it is */
    } else if (canvas_say_cannot(dst)) {
        return;
    }
    for (int32_t row = 0; row < from.h; row++) {
        draw_row(dst->px + (int64_t)(y + row) * dst->stride + x,
                 src->px + (int64_t)(from.y + row) * src->stride + from.x, from.w, opacity);
    }
}

void canvas_copy(struct canvas *dst, int32_t x, int32_t y, const struct canvas *src, struct canvas_rect from) {
    if (!overlap(dst, &x, &y, src, &from)) {
        return;
    }
    if (nothing_see_through(src, from)) {
        canvas_say_pixels(dst, (struct canvas_rect){x, y, from.w, from.h});
    } else if (canvas_say_cannot(dst)) {
        return;
    }
    for (int32_t row = 0; row < from.h; row++) {
        memcpy(dst->px + (int64_t)(y + row) * dst->stride + x, src->px + (int64_t)(from.y + row) * src->stride + from.x,
               (size_t)from.w * sizeof *dst->px);
    }
}
