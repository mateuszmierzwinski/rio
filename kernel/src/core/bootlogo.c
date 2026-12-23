#include "core/bootlogo.h"

#include <stddef.h>

#include "core/bootlogo_art.h"

/* ── layout: every length in 1/1080 of the frame's height ─────────────── */

#define DESIGN_HEIGHT 1080
#define SUB 4 /* samples a pixel, each way: 16 for an edge's coverage */

#define MARK_TOP 300      /* the logo's top */
#define ART_HEIGHT 263    /* its height: bootlogo_art_1080's */
#define BAR_TOP 640       /* under the logo */
#define WORD_TOP 672      /* the status line, under the bar (Matt, 2026-12-23) */
#define BAR_WIDTH 330     /* a thin track with round ends (Matt, 2026-12-23: a modern bar) */
#define BAR_HEIGHT 9
#define PILL_WIDTH 110    /* what runs back and forth in it */

/* The layout of one frame, in its own pixels. */
struct layout {
    int32_t mark_top, art_height;
    int32_t word_top;
    int32_t bar_left, bar_top, bar_width, bar_height, pill;
};

static int32_t scaled(uint32_t height, int32_t v) {
    return (int32_t)((int64_t)v * height / DESIGN_HEIGHT);
}

static void lay_out(const struct bootlogo_frame *f, struct layout *l) {
    uint32_t h = f->height;
    l->mark_top = scaled(h, MARK_TOP);
    l->art_height = scaled(h, ART_HEIGHT);
    l->word_top = scaled(h, WORD_TOP);
    l->bar_width = scaled(h, BAR_WIDTH);
    l->bar_height = scaled(h, BAR_HEIGHT);
    l->bar_left = ((int32_t)f->width - l->bar_width) / 2;
    l->bar_top = scaled(h, BAR_TOP);
    l->bar_height = l->bar_height < 4 ? 4 : l->bar_height;
    l->pill = scaled(h, PILL_WIDTH);
}

/* ── colour ────────────────────────────────────────────────────────────── */

#define RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

/* The ground is a soft gradient, light at the top left and a deeper
 * blue-grey at the bottom right, as the desktop's wallpaper is (Matt,
 * 2026-12-23); the text is the navy of the logo's "OS", the pill the teal
 * and blue of its waves. */
#define GROUND_TL RGB(0xf6, 0xf9, 0xfc)
#define GROUND_TR RGB(0xe9, 0xef, 0xf6)
#define GROUND_BL RGB(0xd2, 0xdd, 0xe9)
#define GROUND_BR RGB(0xb4, 0xc7, 0xda)
#define TRACK RGB(0x10, 0x1e, 0x3e)
#define TRACK_SHARE 14 /* how much of the track's colour lies over the ground, of 100 */
#define PILL_LEFT RGB(0x2b, 0xb3, 0xa3)
#define PILL_RIGHT RGB(0x16, 0x5f, 0xa8)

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

/* The ground's colour at (x, y): between its four corners. */
static uint32_t sky(const struct bootlogo_frame *f, int32_t x, int32_t y) {
    uint32_t top = mix(GROUND_TL, GROUND_TR, x, (int32_t)f->width);
    uint32_t bottom = mix(GROUND_BL, GROUND_BR, x, (int32_t)f->width);
    return mix(top, bottom, y, (int32_t)f->height);
}

/* `ink` laid on `ground` as print on paper: each channel multiplied, so the
 * artwork's white stays the ground and its colours keep their depth. */
static uint32_t multiply(uint32_t ground, uint32_t ink) {
    uint32_t out = 0;
    for (uint32_t shift = 0; shift <= 16u; shift += 8u) {
        out |= (((ground >> shift) & 0xffu) * ((ink >> shift) & 0xffu) / 255u) << shift;
    }
    return out;
}

static void put(const struct bootlogo_frame *f, int32_t x, int32_t y, uint32_t c) {
    if (x >= 0 && y >= 0 && (uint32_t)x < f->width && (uint32_t)y < f->height) {
        f->pixels[(size_t)y * f->stride + (uint32_t)x] = c;
    }
}

/* ── the logo: Matt's artwork, as runs (core/bootlogo_art.h) ───────────── */

#define ART_MAX_WIDTH 1024u

/* The packed logo for a frame `height` lines tall: the one made for 720
 * lines up to that, the one for 1080 above; other sizes are scaled from it. */
static const struct bootlogo_art *art_for(uint32_t height) {
    return height <= 720u ? &bootlogo_art_720 : &bootlogo_art_1080;
}

/* Unpacks line `y` of `art` into colour indices, from the run at `*at`,
 * which it moves past the line. */
static void unpack_line(const struct bootlogo_art *art, uint32_t *at, uint8_t *line) {
    uint32_t x = 0;
    while (x < art->width && *at + 1u < art->run_bytes) {
        uint32_t run = art->runs[*at];
        uint8_t idx = art->runs[*at + 1u];
        for (uint32_t i = 0; i < run && x < art->width; i++) {
            line[x++] = idx;
        }
        *at += 2u;
    }
}

/* The logo, `w` × `h` at (left, top): each line of the frame takes the art's
 * nearest line, each pixel its nearest pixel (the identity when the sizes
 * agree, which is the case at 1080 and 720 lines). */
static void draw_art(const struct bootlogo_frame *f, const struct bootlogo_art *art, int32_t left,
                     int32_t top, uint32_t w, uint32_t h) {
    static uint8_t line[ART_MAX_WIDTH]; /* only the boot draws: never two at once */
    uint32_t at = 0, unpacked = 0;
    for (uint32_t y = 0; y < h; y++) {
        uint32_t src_y = (uint32_t)((uint64_t)y * art->height / h);
        while (unpacked <= src_y) {
            unpack_line(art, &at, line);
            unpacked++;
        }
        for (uint32_t x = 0; x < w; x++) {
            uint8_t idx = line[(uint64_t)x * art->width / w];
            uint32_t ground = sky(f, left + (int32_t)x, top + (int32_t)y);
            put(f, left + (int32_t)x, top + (int32_t)y, idx < art->colours ? multiply(ground, art->palette[idx]) : ground);
        }
    }
}

static void draw_mark(const struct bootlogo_frame *f, const struct layout *l) {
    const struct bootlogo_art *art = art_for(f->height);
    uint32_t h = (uint32_t)l->art_height, w = (uint32_t)((uint64_t)art->width * h / art->height);
    if (art->width <= ART_MAX_WIDTH && w > 0u) {
        draw_art(f, art, ((int32_t)f->width - (int32_t)w) / 2, l->mark_top, w, h);
    }
}

/* ── the status line: words set in Inter, as pictures (bootlogo_art.h) ─── */

#define MODE_LINES_SMALL 720u /* the words and the logo are made for 720 and for 1080 lines */
#define MODE_LINES_LARGE 1080u

/* The picture of `status` for a frame `height` lines tall; NULL for a status
 * that is none. */
static const struct bootlogo_art *word_for(uint32_t height, enum bootlogo_status status) {
    static const struct bootlogo_art *const small[BOOTLOGO_STATUSES] = {
        &bootlogo_word_starting_720, &bootlogo_word_restarting_720, &bootlogo_word_shutting_down_720};
    static const struct bootlogo_art *const large[BOOTLOGO_STATUSES] = {
        &bootlogo_word_starting_1080, &bootlogo_word_restarting_1080, &bootlogo_word_shutting_down_1080};
    if ((uint32_t)status >= BOOTLOGO_STATUSES) {
        return NULL;
    }
    return height <= MODE_LINES_SMALL ? small[status] : large[status];
}

/* The status line, centred under the bar: at the size it was made for when
 * the frame is one of the two modes, scaled with the frame otherwise. */
static void draw_word(const struct bootlogo_frame *f, const struct layout *l, enum bootlogo_status status) {
    const struct bootlogo_art *art = word_for(f->height, status);
    uint32_t made_for = f->height <= MODE_LINES_SMALL ? MODE_LINES_SMALL : MODE_LINES_LARGE;
    if (art != NULL && art->width <= ART_MAX_WIDTH) {
        uint32_t w = (uint32_t)((uint64_t)art->width * f->height / made_for);
        uint32_t h = (uint32_t)((uint64_t)art->height * f->height / made_for);
        if (w > 0u && h > 0u) {
            draw_art(f, art, ((int32_t)f->width - (int32_t)w) / 2, l->word_top, w, h);
        }
    }
}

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

/* Samples of pixel (x, y), of SUB * SUB, inside a pill `width` wide from
 * `left`, as tall as the bar and round at both ends. */
static int32_t pill_coverage(const struct layout *l, int32_t x, int32_t y, int32_t left, int32_t width) {
    int32_t hits = 0, r = l->bar_height * SUB / 2;
    int32_t x0 = left * SUB, y0 = l->bar_top * SUB, x1 = (left + width) * SUB, y1 = (l->bar_top + l->bar_height) * SUB;
    for (int32_t j = 0; j < SUB; j++) {
        for (int32_t i = 0; i < SUB; i++) {
            hits += in_rounded(x * SUB + i, y * SUB + j, x0, y0, x1, y1, r) ? 1 : 0;
        }
    }
    return hits;
}

/* Where the pill's left end is at `frame`: eased at both ends of its
 * travel (3b^2 - 2b^3 over the bounce), so it slows, turns and speeds up. */
static int32_t pill_left(const struct layout *l, uint32_t frame) {
    int64_t n = (int64_t)BOOTLOGO_SWEEP_FRAMES, b = (int64_t)bootlogo_bounce(frame);
    int64_t travel = l->bar_width - l->pill;
    return l->bar_left + (int32_t)(travel * b * b * (3 * n - 2 * b) / (n * n * n));
}

/* The bar's pixel at (x, y): the ground, the track's shade over it, the
 * pill over that, teal at the track's left to blue at its right. */
static uint32_t bar_pixel(const struct bootlogo_frame *f, const struct layout *l, int32_t x, int32_t y,
                          int32_t pill_at) {
    int32_t track = pill_coverage(l, x, y, l->bar_left, l->bar_width);
    int32_t pill = pill_coverage(l, x, y, pill_at, l->pill);
    uint32_t under = mix(sky(f, x, y), TRACK, track * TRACK_SHARE, SUB * SUB * 100);
    return mix(under, mix(PILL_LEFT, PILL_RIGHT, x - l->bar_left, l->bar_width), pill, SUB * SUB);
}

/* The bar with its pill `width` wide from `left`. */
static void draw_bar_with(const struct bootlogo_frame *f, struct layout *l, int32_t left, int32_t width) {
    l->pill = width;
    for (int32_t y = l->bar_top; y < l->bar_top + l->bar_height; y++) {
        for (int32_t x = l->bar_left; x < l->bar_left + l->bar_width; x++) {
            put(f, x, y, bar_pixel(f, l, x, y, left));
        }
    }
}

static void draw_bar(const struct bootlogo_frame *f, struct layout *l, uint32_t frame) {
    draw_bar_with(f, l, pill_left(l, frame), l->pill);
}

/* ── the screen ────────────────────────────────────────────────────────── */

static bool fits(const struct bootlogo_frame *f) {
    return f->pixels != NULL && f->width >= BOOTLOGO_MIN_WIDTH && f->height >= BOOTLOGO_MIN_HEIGHT &&
           f->stride >= f->width;
}

/* The ground over the whole frame: each line's two ends first, so a pixel
 * costs one mix, not three. */
static void draw_sky(const struct bootlogo_frame *f) {
    for (uint32_t y = 0; y < f->height; y++) {
        uint32_t left = sky(f, 0, (int32_t)y), right = sky(f, (int32_t)f->width, (int32_t)y);
        for (uint32_t x = 0; x < f->width; x++) {
            f->pixels[(size_t)y * f->stride + x] = mix(left, right, (int32_t)x, (int32_t)f->width);
        }
    }
}

bool bootlogo_draw(const struct bootlogo_frame *f, uint32_t frame) {
    return bootlogo_draw_saying(f, frame, BOOTLOGO_STARTING);
}

bool bootlogo_draw_saying(const struct bootlogo_frame *f, uint32_t frame, enum bootlogo_status status) {
    struct layout l;
    if (!fits(f)) {
        return false;
    }
    lay_out(f, &l);
    draw_sky(f);
    draw_mark(f, &l);
    draw_word(f, &l, status);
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

struct bootlogo_rows bootlogo_draw_progress(const struct bootlogo_frame *f, uint32_t permille) {
    struct layout l;
    int32_t filled;
    if (!fits(f)) {
        return (struct bootlogo_rows){0u, 0u};
    }
    lay_out(f, &l);
    permille = permille > BOOTLOGO_DONE ? BOOTLOGO_DONE : permille;
    filled = (int32_t)((int64_t)l.bar_width * permille / BOOTLOGO_DONE);
    draw_bar_with(f, &l, l.bar_left, filled < l.bar_height ? l.bar_height : filled); /* never less than a dot */
    return (struct bootlogo_rows){(uint32_t)l.bar_top, (uint32_t)l.bar_height};
}
