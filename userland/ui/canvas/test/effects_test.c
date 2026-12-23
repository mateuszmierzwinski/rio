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

/* A window 60 x 40 with a tab 24 wide, 12 high, flaring 8 to the body. */
static void test_tab_shape(void) {
    const struct canvas_tab t = {.width = 24, .height = 12, .flare = 8, .corner = 4};
    struct canvas sub = {pixels, 60, 40, W};
    clear(0xffffffffu);
    canvas_tab_shape(&sub, &t, 4);
    CHECK(canvas_tab_edge(&t, 0.0f) > 19.99f && canvas_tab_edge(&t, 0.0f) < 20.01f);   /* from width - corner */
    CHECK(canvas_tab_edge(&t, 12.0f) > 31.99f && canvas_tab_edge(&t, 12.0f) < 32.01f); /* to width + flare */
    CHECK(canvas_tab_edge(&t, 6.0f) > 25.9f && canvas_tab_edge(&t, 6.0f) < 26.1f);     /* halfway down, half out */
    /* one S, level at both ends: it runs furthest sideways at the top and the foot, least in the middle */
    CHECK(canvas_tab_edge(&t, 1.0f) - canvas_tab_edge(&t, 0.0f) > 2.0f * (canvas_tab_edge(&t, 6.5f) - canvas_tab_edge(&t, 5.5f)));
    CHECK(canvas_tab_edge(&t, 12.0f) - canvas_tab_edge(&t, 11.0f) > 2.0f * (canvas_tab_edge(&t, 6.5f) - canvas_tab_edge(&t, 5.5f)));
    CHECK(canvas_get(&c, 10, 6) == 0xffffffffu);                    /* inside the tab */
    CHECK(canvas_get(&c, 23, 0) == 0);                              /* past its rounded top right */
    CHECK(canvas_get(&c, 45, 6) == 0 && canvas_get(&c, 59, 0) == 0); /* right of it: not the window */
    CHECK(canvas_get(&c, 45, 25) == 0xffffffffu && canvas_get(&c, 2, 25) == 0xffffffffu); /* the body */
    CHECK(canvas_get(&c, 0, 0) == 0 && canvas_get(&c, 59, 39) == 0 && canvas_get(&c, 0, 39) == 0); /* corners */
    CHECK(canvas_get(&c, 59, 12) == 0);            /* the body's top right is rounded */
    CHECK(canvas_get(&c, 0, 12) == 0xffffffffu);   /* its top left meets the tab: square */
    CHECK(canvas_get(&c, 60, 20) == 0xffffffffu);  /* outside the canvas it was given */
    uint32_t a = canvas_get(&c, 27, 8) >> 24;      /* on the edge: in part */
    CHECK(a > 0 && a < 255);
}

static void test_tab_contains_agrees_with_the_shape(void) {
    const struct canvas_tab t = {.width = 24, .height = 12, .flare = 8, .corner = 5};
    struct canvas sub = {pixels, 60, 40, W};
    int disagree = 0;
    clear(0xffffffffu);
    canvas_tab_shape(&sub, &t, 0);
    for (int32_t y = 0; y < 40; y++) {
        for (int32_t x = 0; x < 60; x++) {
            bool kept = (canvas_get(&c, x, y) >> 24) >= 128u;
            disagree += kept != canvas_tab_contains(&t, 60, 40, x, y) ? 1 : 0;
        }
    }
    CHECK(disagree == 0);
    CHECK(!canvas_tab_contains(&t, 60, 40, -1, 30) && !canvas_tab_contains(&t, 60, 40, 60, 30) &&
          !canvas_tab_contains(&t, 60, 40, 10, 40));
    const struct canvas_tab none = {.width = 60, .height = 0, .flare = 0}; /* no tab: the whole rectangle */
    CHECK(canvas_tab_contains(&none, 60, 40, 59, 0) && canvas_tab_edge(&none, 5.0f) == 60.0f);
}

/* The edge is one curve: no step where the corner's arc hands over to the S,
 * and it never turns back on itself (the spike a first version had). */
static void test_tab_edge_is_smooth(void) {
    const struct canvas_tab t = {.width = 120, .height = 36, .flare = 18, .corner = 10};
    float last = canvas_tab_edge(&t, 0.0f);
    int backwards = 0, jumps = 0;
    for (int i = 1; i <= 3600; i++) {
        float e = canvas_tab_edge(&t, (float)i * 0.01f);
        backwards += e < last - 1e-4f ? 1 : 0;
        jumps += e - last > 0.5f ? 1 : 0;
        last = e;
    }
    CHECK(backwards == 0 && jumps == 0 && last == 138.0f);
}

/* A tab's shadow lies under the window's shape: right of the tab, above the
 * body, it is no darker than the open wallpaper the same distance away. */
static void test_tab_shadow_follows_the_shape(void) {
    const struct canvas_tab t = {.width = 16, .height = 12, .flare = 4, .corner = 3};
    clear(0);
    CHECK(canvas_tab_shadow(&c, 0, 0, 60, 40, &t, 4, 8, 0xff000000u) == 0);
    CHECK((canvas_get(&c, 30, 20) >> 24) > (canvas_get(&c, 45, 2) >> 24));      /* under the body vs beside the tab */
    CHECK((canvas_get(&c, 8, 6) >> 24) > (canvas_get(&c, 45, 2) >> 24) + 40u);  /* under the tab vs beside it */
}

static void test_triangle(void) {
    const float cw[6] = {4.0f, 4.0f, 40.0f, 4.0f, 4.0f, 40.0f}, ccw[6] = {4.0f, 4.0f, 4.0f, 40.0f, 40.0f, 4.0f};
    clear(0);
    canvas_triangle(&c, cw, 0xff0000ffu);
    CHECK(canvas_get(&c, 10, 10) == 0xff0000ffu && canvas_get(&c, 35, 35) == 0 && canvas_get(&c, 3, 3) == 0);
    uint32_t a = canvas_get(&c, 22, 21) >> 24; /* on the long edge */
    CHECK(a > 0 && a < 255);
    clear(0);
    canvas_triangle(&c, ccw, 0xff0000ffu); /* the other winding: the same triangle */
    CHECK(canvas_get(&c, 10, 10) == 0xff0000ffu && canvas_get(&c, 35, 35) == 0);
    const float off[6] = {-100.0f, -100.0f, 1000.0f, -100.0f, -100.0f, 1000.0f};
    canvas_triangle(&c, off, 0xff00ff00u); /* past every edge: clipped */
    CHECK(canvas_get(&c, 0, 0) == 0xff00ff00u && canvas_get(&c, W - 1, H - 1) == 0xff00ff00u);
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
    RUN(test_tab_shape);
    RUN(test_triangle);
    RUN(test_tab_edge_is_smooth);
    RUN(test_tab_shadow_follows_the_shape);
    RUN(test_tab_contains_agrees_with_the_shape);
    return check_failures != 0;
}
