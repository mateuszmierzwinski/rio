#include "list.h"
#include "effects.h"

#define FIX 16
#define ONE (1 << FIX)

/* a toward b by t / 256, two channels a multiply: red-blue, then alpha-green,
 * each lane 16 bits wide, which 255 x 256 fits. */
static uint32_t lerp(uint32_t a, uint32_t b, uint32_t t) {
    uint32_t s = 256u - t;
    uint32_t rb = ((a & 0x00ff00ffu) * s + (b & 0x00ff00ffu) * t) >> 8 & 0x00ff00ffu;
    uint32_t ag = ((a >> 8 & 0x00ff00ffu) * s + (b >> 8 & 0x00ff00ffu) * t) & 0xff00ff00u;
    return rb | ag;
}

/* Where destination 0 samples, and how far each next one moves, in 16.16:
 * pixel centres aligned. */
static void stepping(int32_t from_size, int32_t to_size, int64_t *start, int64_t *step) {
    *step = ((int64_t)from_size << FIX) / to_size;
    *start = *step / 2 - ONE / 2;
}

static int64_t clamp_pos(int64_t pos, int32_t size) {
    int64_t last = (int64_t)(size - 1) << FIX;
    return pos < 0 ? 0 : pos > last ? last : pos;
}

#define ROW_MAX 4096 /* the widest destination row scaled in one go */

/* Source row `sy` (an index into `from`) scaled across into `out`: the clip's
 * columns, stepping in 16.16. */
static void scale_row(const struct canvas *src, struct canvas_rect from, int32_t sy, int64_t sx, int64_t step,
                      uint32_t *out, int32_t n) {
    const uint32_t *row = src->px + (int64_t)(from.y + sy) * src->stride + from.x;
    for (int32_t i = 0; i < n; i++, sx += step) {
        int64_t pos = clamp_pos(sx, from.w);
        int32_t x0 = (int32_t)(pos >> FIX), x1 = x0 + 1 < from.w ? x0 + 1 : from.w - 1;
        out[i] = lerp(row[x0], row[x1], (uint32_t)((pos & (ONE - 1)) >> (FIX - 8)));
    }
}

/* The destination rows' two source rows, scaled across, kept from one row to
 * the next: a source row is scaled across once, not once a destination row.
 * Measured: this halved a 64 x 32 patch scaled to 600 x 400 on the U74. */
struct rows {
    uint32_t line[2][ROW_MAX];
    int32_t have[2]; /* which source rows they hold; -1: none */
};

static const uint32_t *scaled_row(struct rows *r, const struct canvas *src, struct canvas_rect from, int32_t sy,
                                  int64_t sx, int64_t step, int32_t n) {
    int slot = sy & 1;
    if (r->have[slot] != sy) {
        scale_row(src, from, sy, sx, step, r->line[slot], n);
        r->have[slot] = sy;
    }
    return r->line[slot];
}

/* One scaling, worked out: the source rectangle, where the clip's first column
 * and the destination's first row sample (16.16) and how far each next one
 * moves, and whether it draws over. */
struct scaling {
    const struct canvas *src;
    struct canvas_rect from;
    int64_t x_start, x_step, y_start, y_step;
    bool over;
};

/* Destination row y's columns x0 .. x0 + n of the clip: the vertical lerp of
 * its two source rows, already scaled across. */
static void scale_into_row(const struct scaling *k, struct rows *rows, int32_t y_index, int32_t x0, int32_t n,
                           uint32_t *row) {
    int64_t sy = clamp_pos(k->y_start + y_index * k->y_step, k->from.h);
    int32_t y0 = (int32_t)(sy >> FIX), y1 = y0 + 1 < k->from.h ? y0 + 1 : k->from.h - 1;
    int64_t sx = k->x_start + x0 * k->x_step;
    const uint32_t *a = scaled_row(rows, k->src, k->from, y0, sx, k->x_step, n);
    const uint32_t *b = scaled_row(rows, k->src, k->from, y1, sx, k->x_step, n);
    uint32_t t = (uint32_t)((sy & (ONE - 1)) >> (FIX - 8));
    for (int32_t i = 0; i < n; i++) {
        uint32_t p = lerp(a[i], b[i], t);
        row[i] = k->over ? canvas_over(p, row[i]) : p;
    }
}

/* Scaled, and either put in place or drawn over what is there; in bands of
 * ROW_MAX columns for a destination wider than the row cache. */
static void scale(struct canvas *dst, struct canvas_rect to, const struct canvas *src, struct canvas_rect from,
                  bool over) {
    static struct rows rows; /* 32 KiB: off the stack; the desktop draws from one thread */
    struct canvas_rect clip = canvas_clip(dst, to);
    struct scaling k = {.src = src, .from = canvas_clip(src, from), .over = over};
    if (k.from.w == 0 || k.from.h == 0 || to.w <= 0 || to.h <= 0) {
        return;
    }
    stepping(k.from.w, to.w, &k.x_start, &k.x_step);
    stepping(k.from.h, to.h, &k.y_start, &k.y_step);
    k.x_start += (clip.x - to.x) * k.x_step;
    for (int32_t x0 = 0; x0 < clip.w; x0 += ROW_MAX) {
        int32_t n = clip.w - x0 < ROW_MAX ? clip.w - x0 : ROW_MAX;
        rows.have[0] = rows.have[1] = -1;
        for (int32_t y = clip.y; y < clip.y + clip.h; y++) {
            scale_into_row(&k, &rows, y - to.y, x0, n, dst->px + (int64_t)y * dst->stride + clip.x + x0);
        }
    }
}

void canvas_scale(struct canvas *dst, struct canvas_rect to, const struct canvas *src, struct canvas_rect from) {
    if (canvas_say_cannot(dst)) {
        return;
    }
    scale(dst, to, src, from, false);
}

void canvas_scale_over(struct canvas *dst, struct canvas_rect to, const struct canvas *src, struct canvas_rect from) {
    if (canvas_say_cannot(dst)) {
        return;
    }
    scale(dst, to, src, from, true);
}
