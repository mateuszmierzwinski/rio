#include "core/bootlogo.h"

#include <stddef.h>

/* ── layout: every length in 1/1080 of the frame's height ─────────────── */

#define DESIGN_HEIGHT 1080
#define SUB 4 /* samples a pixel, each way: 16 for an edge's coverage */

#define MARK_TOP 352      /* the letters' top */
#define CAP 176           /* their height */
#define STROKE 30         /* their stroke */
#define LETTER_GAP 38     /* between letters */
#define CAPTION_TOP 584   /* "QUOKKAOS ON MINIKERN" */
#define STATUS_TOP 676    /* "STARTING UP" */
#define DOT 3             /* one font pixel */
#define BAR_TOP 724
#define BAR_WIDTH 360
#define BAR_HEIGHT 24
#define BAR_BORDER 2
#define BAR_RADIUS 7
#define BAR_PAD 4         /* between the border and the blocks */
#define BLOCK_WIDTH 20
#define BLOCK_GAP 6
#define BLOCKS 3

/* The layout of one frame, in its own pixels. */
struct layout {
    int32_t cap, stroke, gap, mark_left, mark_top, mark_width;
    int32_t caption_top, status_top, dot;
    int32_t bar_left, bar_top, bar_width, bar_height, border, radius, pad, block, block_gap;
};

static int32_t scaled(uint32_t height, int32_t v) {
    return (int32_t)((int64_t)v * height / DESIGN_HEIGHT);
}

/* The width of "RIO" at cap height `cap` and stroke `stroke`: R, I and a
 * round O, with two gaps. */
static int32_t mark_width(const struct layout *l) {
    return l->cap * 72 / 100 + l->gap + l->stroke + l->gap + l->cap;
}

static void lay_out(const struct bootlogo_frame *f, struct layout *l) {
    uint32_t h = f->height;
    l->cap = scaled(h, CAP);
    l->stroke = scaled(h, STROKE);
    l->gap = scaled(h, LETTER_GAP);
    l->mark_top = scaled(h, MARK_TOP);
    l->mark_width = mark_width(l);
    l->mark_left = ((int32_t)f->width - l->mark_width) / 2;
    l->caption_top = scaled(h, CAPTION_TOP);
    l->status_top = scaled(h, STATUS_TOP);
    l->dot = scaled(h, DOT) < 1 ? 1 : scaled(h, DOT);
    l->bar_width = scaled(h, BAR_WIDTH);
    l->bar_height = scaled(h, BAR_HEIGHT);
    l->bar_left = ((int32_t)f->width - l->bar_width) / 2;
    l->bar_top = scaled(h, BAR_TOP);
    l->border = scaled(h, BAR_BORDER) < 1 ? 1 : scaled(h, BAR_BORDER);
    l->radius = scaled(h, BAR_RADIUS);
    l->pad = scaled(h, BAR_PAD);
    l->block = scaled(h, BLOCK_WIDTH);
    l->block_gap = scaled(h, BLOCK_GAP);
}

/* ── colour ────────────────────────────────────────────────────────────── */

#define RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

#define SKY_TOP RGB(0x02, 0x04, 0x0a)
#define SKY_BOTTOM RGB(0x0b, 0x16, 0x2c)
#define MARK_FROM RGB(0x2e, 0xc4, 0xb6)  /* teal, at the R */
#define MARK_TO RGB(0x3a, 0x86, 0xff)    /* blue, at the O */
#define CAPTION RGB(0x7a, 0x86, 0x9c)
#define STATUS RGB(0xc4, 0xcc, 0xd8)
#define TRACK_EDGE RGB(0x5a, 0x66, 0x7e)
#define TRACK_FILL RGB(0x05, 0x09, 0x14)
#define BLOCK_TOP RGB(0x7c, 0xb2, 0xff)
#define BLOCK_BOTTOM RGB(0x1c, 0x5a, 0xd6)

/* `a` to `b` by `num`/`den`, each channel. */
static uint32_t mix(uint32_t a, uint32_t b, int32_t num, int32_t den) {
    uint32_t out = 0;
    if (den <= 0) {
        return a;
    }
    num = num < 0 ? 0 : num > den ? den : num;
    for (uint32_t shift = 0; shift <= 16u; shift += 8u) {
        int32_t ca = (int32_t)((a >> shift) & 0xffu), cb = (int32_t)((b >> shift) & 0xffu);
        out |= (uint32_t)(ca + (cb - ca) * num / den) << shift;
    }
    return out;
}

static uint32_t sky(const struct bootlogo_frame *f, uint32_t y) {
    return mix(SKY_TOP, SKY_BOTTOM, (int32_t)y, (int32_t)f->height);
}

static void put(const struct bootlogo_frame *f, int32_t x, int32_t y, uint32_t c) {
    if (x >= 0 && y >= 0 && (uint32_t)x < f->width && (uint32_t)y < f->height) {
        f->pixels[(size_t)y * f->stride + (uint32_t)x] = c;
    }
}

/* ── shapes, tested at sample points in 1/SUB pixel ───────────────────── */

/* A shape: whether sample (sx, sy) — in 1/SUB pixel, frame coordinates —
 * is inside it. Rectangles, rings and a slanted bar make the letters. */
struct shape {
    int32_t kind;
    int32_t x0, y0, x1, y1; /* rect and slant: the box; ring: centre, radii */
    int32_t a, b;           /* slant: left edge's x at the top and at the bottom */
};

enum { RECT, RING, HALF_RING, SLANT };

static bool in_rect(const struct shape *s, int32_t sx, int32_t sy) {
    return sx >= s->x0 && sx < s->x1 && sy >= s->y0 && sy < s->y1;
}

/* A ring centred at (x0, y0) between radii y1 (inner) and x1 (outer); the
 * half ring keeps only the right side, the bowl of an R. */
static bool in_ring(const struct shape *s, int32_t sx, int32_t sy) {
    int64_t dx = sx - s->x0, dy = sy - s->y0, d = dx * dx + dy * dy;
    bool ring = d < (int64_t)s->x1 * s->x1 && d >= (int64_t)s->y1 * s->y1;
    return s->kind == HALF_RING ? ring && dx >= 0 : ring;
}

/* A bar leaning right: rows y0 to y1, its left edge moving from a to b,
 * x1 wide. */
static bool in_slant(const struct shape *s, int32_t sx, int32_t sy) {
    int32_t left;
    if (sy < s->y0 || sy >= s->y1) {
        return false;
    }
    left = s->a + (int32_t)((int64_t)(s->b - s->a) * (sy - s->y0) / (s->y1 - s->y0));
    return sx >= left && sx < left + s->x1;
}

static bool inside(const struct shape *s, int32_t sx, int32_t sy) {
    switch (s->kind) {
    case RECT:
        return in_rect(s, sx, sy);
    case SLANT:
        return in_slant(s, sx, sy);
    default:
        return in_ring(s, sx, sy);
    }
}

/* ── the mark ──────────────────────────────────────────────────────────── */

#define MARK_SHAPES 8u

static struct shape rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    return (struct shape){RECT, x0 * SUB, y0 * SUB, x1 * SUB, y1 * SUB, 0, 0};
}

/* The R: a stem, a top and a middle bar, a bowl joining them, and a leg.
 * `x` and `y` are its top left; `w` is its width. */
static uint32_t letter_r(const struct layout *l, int32_t x, int32_t y, struct shape *out) {
    int32_t s = l->stroke, w = l->cap * 72 / 100, bowl = l->cap * 56 / 100;
    int32_t r = bowl / 2, cx = x + w - r;
    out[0] = rect(x, y, x + s, y + l->cap);
    out[1] = rect(x, y, cx, y + s);
    out[2] = rect(x, y + bowl - s, cx, y + bowl);
    out[3] = (struct shape){HALF_RING, cx * SUB, (y + r) * SUB, r * SUB, (r - s) * SUB, 0, 0};
    out[4] = (struct shape){SLANT, 0, (y + bowl - s) * SUB, s * 115 / 100 * SUB, (y + l->cap) * SUB,
                            (cx - s * 70 / 100) * SUB, (x + w - s * 115 / 100) * SUB};
    return 5u;
}

/* "RIO": the R, a stem for the I, a ring for the O. */
static uint32_t mark_shapes(const struct layout *l, struct shape out[MARK_SHAPES]) {
    int32_t x = l->mark_left, y = l->mark_top, half = l->cap / 2;
    uint32_t n = letter_r(l, x, y, out);
    x += l->cap * 72 / 100 + l->gap;
    out[n++] = rect(x, y, x + l->stroke, y + l->cap);
    x += l->stroke + l->gap;
    out[n++] = (struct shape){RING, (x + half) * SUB, (y + half) * SUB, half * SUB,
                              (half - l->stroke) * SUB, 0, 0};
    return n;
}

/* How many of a pixel's SUB × SUB samples fall in any of the shapes. */
static int32_t coverage(const struct shape *s, uint32_t n, int32_t x, int32_t y) {
    int32_t hits = 0;
    for (int32_t j = 0; j < SUB; j++) {
        for (int32_t i = 0; i < SUB; i++) {
            for (uint32_t k = 0; k < n; k++) {
                if (inside(&s[k], x * SUB + i, y * SUB + j)) {
                    hits++;
                    break;
                }
            }
        }
    }
    return hits;
}

/* The mark, teal to blue from left to right, its edges blended into the sky. */
static void draw_mark(const struct bootlogo_frame *f, const struct layout *l) {
    struct shape s[MARK_SHAPES];
    uint32_t n = mark_shapes(l, s);
    for (int32_t y = l->mark_top; y < l->mark_top + l->cap; y++) {
        for (int32_t x = l->mark_left; x < l->mark_left + l->mark_width; x++) {
            int32_t c = coverage(s, n, x, y);
            uint32_t ink = mix(MARK_FROM, MARK_TO, x - l->mark_left, l->mark_width);
            if (c != 0) {
                put(f, x, y, mix(sky(f, (uint32_t)y), ink, c, SUB * SUB));
            }
        }
    }
}

/* ── text: a 5×7 font of capitals, drawn in square dots ──────────────── */

/* Each glyph is seven rows of five bits, the leftmost pixel in bit 4. */
static const uint8_t capitals[26][7] = {
    {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e},
    {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e}, {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e},
    {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}, {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10},
    {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f}, {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11},
    {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0c},
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f},
    {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
    {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}, {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10},
    {0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d}, {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11},
    {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}, {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04},
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0a}, {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11},
    {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04}, {0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f},
};

#define GLYPH_ADVANCE 8 /* five dots, then three of space: letter-spaced */

static void draw_glyph(const struct bootlogo_frame *f, int32_t x, int32_t y, int32_t dot,
                       char ch, uint32_t ink) {
    const uint8_t *g = capitals[ch - 'A'];
    for (int32_t row = 0; row < 7 * dot; row++) {
        for (int32_t col = 0; col < 5 * dot; col++) {
            if ((g[row / dot] >> (4 - col / dot) & 1u) != 0) {
                put(f, x + col, y + row, ink);
            }
        }
    }
}

/* A line of capitals and spaces, centred; anything else is a space. */
static void draw_text(const struct bootlogo_frame *f, const char *text, int32_t y, int32_t dot,
                      uint32_t ink) {
    int32_t n = 0, x;
    while (text[n] != '\0') {
        n++;
    }
    x = ((int32_t)f->width - (n * GLYPH_ADVANCE - 3) * dot) / 2;
    for (int32_t i = 0; i < n; i++, x += GLYPH_ADVANCE * dot) {
        if (text[i] >= 'A' && text[i] <= 'Z') {
            draw_glyph(f, x, y, dot, text[i], ink);
        }
    }
}

/* ── the bar ───────────────────────────────────────────────────────────── */

uint32_t bootlogo_bounce(uint32_t frame) {
    uint32_t step = frame % (2u * BOOTLOGO_SWEEP_FRAMES);
    return step <= BOOTLOGO_SWEEP_FRAMES ? step : 2u * BOOTLOGO_SWEEP_FRAMES - step;
}

/* Whether sample (sx, sy) is inside a rectangle with corners rounded to
 * `r`, all in 1/SUB pixel. */
static bool in_rounded(int32_t sx, int32_t sy, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                       int32_t r) {
    int32_t cx = sx < x0 + r ? x0 + r : sx >= x1 - r ? x1 - r - 1 : sx;
    int32_t cy = sy < y0 + r ? y0 + r : sy >= y1 - r ? y1 - r - 1 : sy;
    int64_t dx = sx - cx, dy = sy - cy;
    if (sx < x0 || sx >= x1 || sy < y0 || sy >= y1) {
        return false;
    }
    return dx * dx + dy * dy <= (int64_t)r * r;
}

/* Samples of a pixel inside the rounded box, inset by `in` pixels. */
static int32_t rounded_coverage(const struct layout *l, int32_t x, int32_t y, int32_t in) {
    int32_t hits = 0, r = (l->radius - in) * SUB;
    int32_t x0 = (l->bar_left + in) * SUB, y0 = (l->bar_top + in) * SUB;
    int32_t x1 = (l->bar_left + l->bar_width - in) * SUB, y1 = (l->bar_top + l->bar_height - in) * SUB;
    for (int32_t j = 0; j < SUB; j++) {
        for (int32_t i = 0; i < SUB; i++) {
            hits += in_rounded(x * SUB + i, y * SUB + j, x0, y0, x1, y1, r < 0 ? 0 : r) ? 1 : 0;
        }
    }
    return hits;
}

/* The track at (x, y): its edge blended into the sky, its dark inside. */
static uint32_t track_pixel(const struct bootlogo_frame *f, const struct layout *l, int32_t x,
                            int32_t y) {
    int32_t outer = rounded_coverage(l, x, y, 0);
    int32_t inner = rounded_coverage(l, x, y, l->border);
    uint32_t edge = mix(sky(f, (uint32_t)y), TRACK_EDGE, outer, SUB * SUB);
    return mix(edge, TRACK_FILL, inner, SUB * SUB);
}

/* The block colour at (x, y), or 0 when no block covers it. Blocks are
 * lit from above: lighter at the top. */
static uint32_t block_pixel(const struct layout *l, int32_t x, int32_t y, uint32_t frame) {
    int32_t top = l->bar_top + l->border + l->pad, height = l->bar_height - 2 * (l->border + l->pad);
    int32_t inner_left = l->bar_left + l->border + l->pad;
    int32_t group = BLOCKS * l->block + (BLOCKS - 1) * l->block_gap;
    int32_t travel = l->bar_width - 2 * (l->border + l->pad) - group;
    int32_t left = inner_left + travel * (int32_t)bootlogo_bounce(frame) / (int32_t)BOOTLOGO_SWEEP_FRAMES;
    int32_t into = x - left;
    if (y < top || y >= top + height || into < 0 || into >= group ||
        into % (l->block + l->block_gap) >= l->block) {
        return 0u;
    }
    return mix(BLOCK_TOP, BLOCK_BOTTOM, y - top, height);
}

static void draw_bar(const struct bootlogo_frame *f, const struct layout *l, uint32_t frame) {
    for (int32_t y = l->bar_top; y < l->bar_top + l->bar_height; y++) {
        for (int32_t x = l->bar_left; x < l->bar_left + l->bar_width; x++) {
            uint32_t block = block_pixel(l, x, y, frame);
            put(f, x, y, block != 0u ? block : track_pixel(f, l, x, y));
        }
    }
}

/* ── the screen ────────────────────────────────────────────────────────── */

static bool fits(const struct bootlogo_frame *f) {
    return f->pixels != NULL && f->width >= BOOTLOGO_MIN_WIDTH && f->height >= BOOTLOGO_MIN_HEIGHT &&
           f->stride >= f->width;
}

static void draw_sky(const struct bootlogo_frame *f) {
    for (uint32_t y = 0; y < f->height; y++) {
        uint32_t c = sky(f, y);
        for (uint32_t x = 0; x < f->width; x++) {
            f->pixels[(size_t)y * f->stride + x] = c;
        }
    }
}

bool bootlogo_draw(const struct bootlogo_frame *f, uint32_t frame) {
    struct layout l;
    if (!fits(f)) {
        return false;
    }
    lay_out(f, &l);
    draw_sky(f);
    draw_mark(f, &l);
    draw_text(f, "QUOKKAOS ON MINIKERN", l.caption_top, l.dot, CAPTION);
    draw_text(f, "STARTING UP", l.status_top, l.dot, STATUS);
    draw_bar(f, &l, frame);
    return true;
}

struct bootlogo_rows bootlogo_draw_bar(const struct bootlogo_frame *f, uint32_t frame) {
    struct layout l;
    if (!fits(f)) {
        return (struct bootlogo_rows){0u, 0u};
    }
    lay_out(f, &l);
    draw_bar(f, &l, frame);
    return (struct bootlogo_rows){(uint32_t)l.bar_top, (uint32_t)l.bar_height};
}
