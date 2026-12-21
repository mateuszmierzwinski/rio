#include "canvas.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define W 16
#define H 8

static uint32_t pixels[H * W];
static struct canvas c = {pixels, W, H, W};

static uint32_t reference_over(uint32_t s, uint32_t d) {
    uint32_t sa = s >> 24, out = 0;
    for (int k = 0; k < 32; k += 8) {
        uint32_t dc = d >> k & 0xffu, sc = s >> k & 0xffu;
        out |= (sc + (dc * (255u - sa) + 127u) / 255u) << k;
    }
    return out;
}

static void test_premultiplied_colours(void) {
    CHECK(canvas_rgba(255, 0, 0, 255) == 0xffff0000u);
    CHECK(canvas_rgba(255, 255, 255, 128) == 0x80808080u);
    CHECK(canvas_rgba(200, 100, 50, 0) == 0);
    for (uint32_t x = 0; x <= 255u * 255u; x++) {
        if (canvas_div255(x) != (x + 127u) / 255u) {
            CHECK(canvas_div255(x) == (x + 127u) / 255u);
            break;
        }
    }
}

/* OVER against the formula, for every source alpha over a spread of
 * backgrounds: exact. */
static void test_over_is_exact(void) {
    int bad = 0;
    for (uint32_t a = 0; a < 256; a++) {
        uint32_t s = a << 24 | (a * 7 / 10) << 16 | (a / 3) << 8 | a;
        for (uint32_t d = 0; d < 0xffffffffu - 0x01010101u * 13; d += 0x01010101u * 13 + 0x00030507u) {
            bad += canvas_over(s, d) != reference_over(s, d);
        }
    }
    CHECK(bad == 0);
}

static void test_clipping(void) {
    struct canvas_rect r = canvas_clip(&c, (struct canvas_rect){-4, -4, 8, 8});
    CHECK(r.x == 0 && r.y == 0 && r.w == 4 && r.h == 4);
    r = canvas_clip(&c, (struct canvas_rect){W - 2, H - 1, 100, 100});
    CHECK(r.w == 2 && r.h == 1);
    CHECK(canvas_clip(&c, (struct canvas_rect){W, 0, 5, 5}).w == 0);
    CHECK(canvas_clip(&c, (struct canvas_rect){0, 0, -5, 5}).w == 0);
    CHECK(canvas_clip(&c, (struct canvas_rect){0x7fffff00, 0, 0x7fffffff, 5}).w == 0); /* no overflow */
    CHECK(canvas_clip(&c, (struct canvas_rect){-0x7fffffff, 0, 0x7fffffff, 5}).w == 0);
    CHECK(canvas_get(&c, -1, 0) == 0 && canvas_get(&c, W, 0) == 0);
}

/* A fill partly outside touches exactly what is inside, nothing else. */
static void test_fill_stays_inside(void) {
    memset(pixels, 0, sizeof pixels);
    canvas_fill(&c, (struct canvas_rect){-3, 2, 6, 3}, 0xff102030u);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool in = x < 3 && y >= 2 && y < 5;
            CHECK(canvas_get(&c, x, y) == (in ? 0xff102030u : 0u));
        }
    }
}

static void test_fill_over_blends(void) {
    canvas_fill(&c, (struct canvas_rect){0, 0, W, H}, 0xff0000ffu);
    canvas_fill_over(&c, (struct canvas_rect){0, 0, 1, 1}, canvas_rgba(255, 0, 0, 128));
    CHECK(canvas_get(&c, 0, 0) == reference_over(canvas_rgba(255, 0, 0, 128), 0xff0000ffu));
    CHECK(canvas_get(&c, 1, 0) == 0xff0000ffu);
}

/* Drawn partly off both canvases, only the overlap lands, at the right place. */
static void test_draw_clips_both_sides(void) {
    uint32_t spx[4 * 4];
    struct canvas s = {spx, 4, 4, 4};
    for (int i = 0; i < 16; i++) {
        spx[i] = 0xff000000u | (uint32_t)i;
    }
    canvas_fill(&c, (struct canvas_rect){0, 0, W, H}, 0);
    canvas_draw(&c, -1, -2, &s, (struct canvas_rect){0, 0, 4, 4}, 255);
    CHECK(canvas_get(&c, 0, 0) == (0xff000000u | 9u)); /* src (1, 2) */
    CHECK(canvas_get(&c, 2, 1) == (0xff000000u | 15u));
    CHECK(canvas_get(&c, 3, 0) == 0 && canvas_get(&c, 0, 2) == 0);
    canvas_draw(&c, 0, 0, &s, (struct canvas_rect){-10, -10, 2, 2}, 255); /* nothing of src there */
    canvas_draw(&c, 5, 5, &s, (struct canvas_rect){0, 0, 4, 4}, 0);
    CHECK(canvas_get(&c, 5, 5) == 0);
    canvas_draw(&c, 5, 5, &s, (struct canvas_rect){0, 0, 4, 4}, 128);
    CHECK(canvas_get(&c, 5, 5) >> 24 == 128u);
}

static void test_copy_replaces(void) {
    uint32_t spx[4] = {0x80000000u, 0, 0xff112233u, 0x01020304u};
    struct canvas s = {spx, 2, 2, 2};
    canvas_fill(&c, (struct canvas_rect){0, 0, W, H}, 0xffffffffu);
    canvas_copy(&c, W - 1, H - 1, &s, (struct canvas_rect){0, 0, 2, 2});
    CHECK(canvas_get(&c, W - 1, H - 1) == 0x80000000u && canvas_get(&c, W - 2, H - 1) == 0xffffffffu);
    canvas_copy(&c, 0, 0, &s, (struct canvas_rect){0, 0, 2, 2});
    CHECK(canvas_get(&c, 1, 0) == 0 && canvas_get(&c, 1, 1) == 0x01020304u);
}

int main(void) {
    RUN(test_premultiplied_colours);
    RUN(test_over_is_exact);
    RUN(test_clipping);
    RUN(test_fill_stays_inside);
    RUN(test_fill_over_blends);
    RUN(test_draw_clips_both_sides);
    RUN(test_copy_replaces);
    return check_failures != 0;
}
