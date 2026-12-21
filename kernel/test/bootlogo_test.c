#include "core/bootlogo.h"

#include <stdlib.h>
#include <string.h>

#include "ktest.h"

#define MARK 0xdeadbeefu /* never written: the screen leaves the top byte 0 */

static struct bootlogo_frame frame_of(uint32_t w, uint32_t h, uint32_t stride) {
    struct bootlogo_frame f = {calloc((size_t)stride * h, 4), w, h, stride};
    return f;
}

static void test_the_bounce_goes_there_and_back(void) {
    KTEST_CHECK(bootlogo_bounce(0) == 0u);
    KTEST_CHECK(bootlogo_bounce(BOOTLOGO_SWEEP_FRAMES) == BOOTLOGO_SWEEP_FRAMES);
    KTEST_CHECK(bootlogo_bounce(BOOTLOGO_SWEEP_FRAMES + 1u) == BOOTLOGO_SWEEP_FRAMES - 1u);
    KTEST_CHECK(bootlogo_bounce(2u * BOOTLOGO_SWEEP_FRAMES) == 0u);
    for (uint32_t i = 0; i < 1000u; i++) {
        KTEST_CHECK(bootlogo_bounce(i) <= BOOTLOGO_SWEEP_FRAMES);
    }
    KTEST_CHECK(bootlogo_bounce(UINT32_MAX) <= BOOTLOGO_SWEEP_FRAMES);
}

/* Both modes draw every pixel of the frame and none past its width. */
static void test_the_screen_fills_the_frame_and_stays_in_it(void) {
    static const uint32_t sizes[][2] = {{1920, 1080}, {1280, 720}, {320, 240}};
    for (uint32_t k = 0; k < 3u; k++) {
        uint32_t w = sizes[k][0], h = sizes[k][1], stride = w + 16u;
        struct bootlogo_frame f = frame_of(w, h, stride);
        for (size_t i = 0; i < (size_t)stride * h; i++) {
            f.pixels[i] = MARK;
        }
        KTEST_CHECK(bootlogo_draw(&f, 7u));
        for (uint32_t y = 0; y < h; y++) {
            KTEST_CHECK(f.pixels[(size_t)y * stride] != MARK && f.pixels[(size_t)y * stride + w - 1u] != MARK);
            KTEST_CHECK(f.pixels[(size_t)y * stride + w] == MARK); /* past the width: untouched */
        }
        free(f.pixels);
    }
}

/* The bar's redraw touches only the lines it names, and the blocks move. */
static void test_the_bar_redraws_only_its_lines(void) {
    struct bootlogo_frame f = frame_of(1920, 1080, 1920), g = frame_of(1920, 1080, 1920);
    struct bootlogo_rows rows;
    size_t line = 1920u * 4u;
    KTEST_CHECK(bootlogo_draw(&f, 0u) && bootlogo_draw(&g, 0u));
    rows = bootlogo_draw_bar(&g, 12u);
    KTEST_CHECK(rows.count > 0u && rows.first + rows.count < 1080u);
    KTEST_CHECK(memcmp(f.pixels, g.pixels, rows.first * line) == 0);
    KTEST_CHECK(memcmp(f.pixels + (rows.first + rows.count) * 1920u, g.pixels + (rows.first + rows.count) * 1920u,
                       (1080u - rows.first - rows.count) * line) == 0);
    KTEST_CHECK(memcmp(f.pixels + rows.first * 1920u, g.pixels + rows.first * 1920u, rows.count * line) != 0);
    free(f.pixels);
    free(g.pixels);
}

/* A frame too small, too narrow a stride, or no pixels: refused, untouched. */
static void test_impossible_frames_are_refused(void) {
    struct bootlogo_frame f = frame_of(319, 240, 319), g = frame_of(640, 480, 600);
    struct bootlogo_frame none = {NULL, 640, 480, 640};
    KTEST_CHECK(!bootlogo_draw(&f, 0u) && f.pixels[0] == 0u);
    KTEST_CHECK(!bootlogo_draw(&g, 0u) && g.pixels[0] == 0u);
    KTEST_CHECK(!bootlogo_draw(&none, 0u));
    KTEST_CHECK(bootlogo_draw_bar(&g, 0u).count == 0u && bootlogo_draw_bar(&none, 0u).count == 0u);
    free(f.pixels);
    free(g.pixels);
}

int main(void) {
    KTEST_RUN(test_the_bounce_goes_there_and_back);
    KTEST_RUN(test_the_screen_fills_the_frame_and_stays_in_it);
    KTEST_RUN(test_the_bar_redraws_only_its_lines);
    KTEST_RUN(test_impossible_frames_are_refused);
    return ktest_failures();
}
