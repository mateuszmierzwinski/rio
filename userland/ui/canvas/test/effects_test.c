#include "effects.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define W 64
#define H 48

static uint32_t pixels[H * W];
static struct canvas c = {pixels, W, H, W};

static void clear(uint32_t color) {
    canvas_fill(&c, (struct canvas_rect){0, 0, W, H}, color);
}

/* Inside full, outside untouched, the corner pixel partial, the edge mid full. */
static void test_round_rect_corners(void) {
    clear(0);
    canvas_round_rect(&c, (struct canvas_rect){8, 8, 40, 24}, 8, 0xffffffffu);
    CHECK(canvas_get(&c, 28, 20) == 0xffffffffu);
    CHECK(canvas_get(&c, 8, 8) == 0 && canvas_get(&c, 47, 31) == 0);
    CHECK(canvas_get(&c, 28, 8) == 0xffffffffu && canvas_get(&c, 8, 20) == 0xffffffffu);
    CHECK(canvas_get(&c, 7, 20) == 0 && canvas_get(&c, 48, 20) == 0);
    uint32_t a = canvas_get(&c, 10, 10) >> 24;
    CHECK(a > 0 && a < 255);
    canvas_round_rect(&c, (struct canvas_rect){0, 0, 4, 4}, 1000, 0xff000000u); /* radius cut to 2 */
    CHECK(canvas_get(&c, 2, 2) == 0xff000000u);
    canvas_round_rect(&c, (struct canvas_rect){-100, -100, 0x7fffffff, 3}, 5, 0xff000000u); /* clipped, no hang */
}

/* A flat picture stays flat; a dot spreads, keeps roughly its sum, and stays put. */
static void test_blur(void) {
    long sum = 0;
    clear(0xff808080u);
    CHECK(canvas_blur(&c, (struct canvas_rect){0, 0, W, H}, 5, 3) == 0);
    CHECK(canvas_get(&c, 0, 0) == 0xff808080u && canvas_get(&c, 33, 21) == 0xff808080u);
    clear(0);
    pixels[24 * W + 32] = 0xffffffffu;
    CHECK(canvas_blur(&c, (struct canvas_rect){0, 0, W, H}, 2, 1) == 0);
    for (int i = 0; i < W * H; i++) {
        sum += (long)(pixels[i] >> 24);
    }
    CHECK(sum > 200 && sum < 300);
    CHECK(canvas_get(&c, 32, 24) == canvas_get(&c, 30, 22) && canvas_get(&c, 33, 24) == canvas_get(&c, 31, 24));
    CHECK(canvas_get(&c, 35, 24) == 0);
    CHECK(canvas_blur(&c, (struct canvas_rect){0, 0, W, H}, 0, 3) == 0 &&
          canvas_blur(&c, (struct canvas_rect){W, H, 5, 5}, 3, 3) == 0);
}

/* Equal sizes copy exactly; a flat source scales flat; a 2-pixel ramp scaled
 * up runs from one end's colour to the other's. */
static void test_scale(void) {
    uint32_t spx[2] = {0xff000000u, 0xffffffffu};
    struct canvas s = {spx, 2, 1, 2};
    clear(0x12345678u);
    canvas_scale(&c, (struct canvas_rect){0, 0, 2, 1}, &s, (struct canvas_rect){0, 0, 2, 1});
    CHECK(canvas_get(&c, 0, 0) == spx[0] && canvas_get(&c, 1, 0) == spx[1]);
    canvas_scale(&c, (struct canvas_rect){0, 1, 40, 3}, &s, (struct canvas_rect){0, 0, 2, 1});
    CHECK(canvas_get(&c, 0, 1) == spx[0] && canvas_get(&c, 39, 3) == spx[1]);
    CHECK((canvas_get(&c, 19, 2) & 0xffu) > 100 && (canvas_get(&c, 19, 2) & 0xffu) < 155);
    CHECK(canvas_get(&c, 40, 1) == 0x12345678u);
    canvas_scale(&c, (struct canvas_rect){0, 0, 10, 10}, &s, (struct canvas_rect){5, 5, 2, 2}); /* nothing of s */
}

/* Frosting a pixel moves it toward white and grey, keeps alpha, stays valid. */
static void test_frost(void) {
    int bad = 0;
    clear(canvas_rgba(255, 0, 0, 200));
    canvas_frost(&c, (struct canvas_rect){0, 0, 1, 1}, 0, 0);
    CHECK(canvas_get(&c, 0, 0) == canvas_rgba(255, 0, 0, 200));
    canvas_frost(&c, (struct canvas_rect){0, 0, 1, 1}, 255, 0);
    CHECK(canvas_get(&c, 0, 0) == 0xc8c8c8c8u);
    for (uint32_t i = 0; i < 4096; i++) {
        uint32_t a = i * 37 % 256, p = canvas_rgba((uint8_t)(i * 13), (uint8_t)(i * 7), (uint8_t)(i * 3), (uint8_t)a);
        pixels[1] = p;
        canvas_frost(&c, (struct canvas_rect){1, 0, 1, 1}, (uint8_t)(i * 5), (uint8_t)(i * 11));
        uint32_t q = pixels[1];
        bad += (q >> 24) != a || (q >> 16 & 0xffu) > a || (q >> 8 & 0xffu) > a || (q & 0xffu) > a;
    }
    CHECK(bad == 0);
}

static void test_shadow(void) {
    clear(0xffffffffu);
    CHECK(canvas_shadow(&c, (struct canvas_rect){16, 12, 32, 24}, 6, 8, canvas_rgba(0, 0, 0, 128)) == 0);
    CHECK((canvas_get(&c, 32, 24) & 0xffu) < 0x90u);  /* darkened under it */
    CHECK((canvas_get(&c, 0, 0) & 0xffu) == 0xffu);    /* untouched far away */
    uint32_t edge = canvas_get(&c, 14, 24) & 0xffu;     /* soft: between the two */
    CHECK(edge > 0x80u && edge < 0xffu);
    CHECK(canvas_shadow(&c, (struct canvas_rect){0, 0, 0, 5}, 6, 8, 0xff000000u) == 0);
}

/* The patch: 64 on the long side in the window's proportion, cut from the
 * window's centre; a flat picture below gives a flat frosted patch. */
static void test_glass_patch(void) {
    static uint32_t ppx[CANVAS_GLASS_PATCH_MAX * CANVAS_GLASS_PATCH_MAX];
    uint32_t big[256 * 256];
    struct canvas below = {big, 256, 256, 256}, patch = {ppx, 0, 0, 0};
    const struct canvas_glass g = {.patch = 64, .blur = 20, .whiten = 40, .grey = 30};
    for (int i = 0; i < 256 * 256; i++) {
        big[i] = 0xff4080c0u;
    }
    CHECK(canvas_glass_patch(&below, (struct canvas_rect){10, 10, 200, 100}, &g, &patch) == 0);
    CHECK(patch.width == 64 && patch.height == 32);
    CHECK(canvas_get(&patch, 0, 0) == canvas_get(&patch, 63, 31));
    CHECK((canvas_get(&patch, 5, 5) & 0xffu) > 0xc0u - 1u && (canvas_get(&patch, 5, 5) >> 16 & 0xffu) > 0x40u);
    CHECK(canvas_glass_patch(&below, (struct canvas_rect){10, 10, 30, 300}, &g, &patch) == 0 && patch.height == 64 &&
          patch.width == 6);
    CHECK(canvas_glass_patch(&below, (struct canvas_rect){10, 10, 0, 300}, &g, &patch) == -1);
    const struct canvas_glass huge = {.patch = 100000, .blur = 20};
    CHECK(canvas_glass_patch(&below, (struct canvas_rect){0, 0, 256, 256}, &huge, &patch) == 0 &&
          patch.width == CANVAS_GLASS_PATCH_MAX);
}

static void test_round_corners(void) {
    clear(0xffffffffu);
    struct canvas sub = {pixels, 20, 10, W};
    canvas_round_corners(&sub, 4);
    CHECK(canvas_get(&c, 0, 0) == 0 && canvas_get(&c, 19, 9) == 0);
    CHECK(canvas_get(&c, 10, 5) == 0xffffffffu && canvas_get(&c, 10, 0) == 0xffffffffu);
    CHECK(canvas_get(&c, 20, 0) == 0xffffffffu); /* outside the canvas it was given */
    uint32_t a = canvas_get(&c, 1, 1) >> 24;
    CHECK(a > 0 && a < 255);
}

static void test_glass_cut_and_finish(void) {
    const struct canvas_glass g = {.patch = 64, .blur = 20};
    struct canvas_rect cut = canvas_glass_cut((struct canvas_rect){100, 50, 640, 320}, &g);
    CHECK(cut.w == 64 && cut.h == 32 && cut.x == 100 + 288 && cut.y == 50 + 144);
    CHECK(canvas_glass_cut((struct canvas_rect){0, 0, -1, 5}, &g).w == 0);
}

int main(void) {
    RUN(test_round_rect_corners);
    RUN(test_blur);
    RUN(test_scale);
    RUN(test_frost);
    RUN(test_shadow);
    RUN(test_glass_patch);
    RUN(test_round_corners);
    RUN(test_glass_cut_and_finish);
    return check_failures != 0;
}
