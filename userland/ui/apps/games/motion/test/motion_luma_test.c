/* motion_luma: which of a camera's sizes is asked for, a picture reduced to
 * the kit's 160 by 120 by the mean of each block, and what cannot be
 * reduced refused with nothing written. */
#include "motion_luma.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define MJPEG 1u

static const struct motion_luma_mode c922[] = {
    {MJPEG, 1920, 1080, 30}, {MJPEG, 1280, 720, 60}, {MJPEG, 640, 480, 30},
    {MOTION_LUMA_YUYV, 1920, 1080, 5}, {MOTION_LUMA_YUYV, 1280, 720, 10}, {MOTION_LUMA_YUYV, 640, 480, 30},
    {MOTION_LUMA_YUYV, 800, 600, 24}, {MOTION_LUMA_YUYV, 640, 360, 30},
};

static void test_the_smallest_fast_uncompressed_size_is_chosen(void) {
    struct motion_luma_mode chosen = {0};
    CHECK(motion_luma_choose(c922, sizeof c922 / sizeof c922[0], &chosen));
    CHECK(chosen.format == MOTION_LUMA_YUYV && chosen.width == 640 && chosen.height == 360 && chosen.fps == 30);
    CHECK(motion_luma_choose(c922, 6, &chosen) && chosen.width == 640 && chosen.height == 480); /* the board's camera as the brief has it */
}

static void test_a_smaller_size_wins_when_it_is_fast_enough(void) {
    const struct motion_luma_mode offered[] = {{MOTION_LUMA_YUYV, 640, 480, 30}, {MOTION_LUMA_YUYV, 320, 240, 25},
                                               {MOTION_LUMA_YUYV, 160, 120, 15}};
    struct motion_luma_mode chosen = {0};
    CHECK(motion_luma_choose(offered, 3, &chosen) && chosen.width == 320 && chosen.fps == 25);
}

static void test_the_fastest_is_chosen_when_none_is_fast_enough(void) {
    const struct motion_luma_mode offered[] = {{MOTION_LUMA_YUYV, 160, 120, 10}, {MOTION_LUMA_YUYV, 640, 480, 20},
                                               {MOTION_LUMA_YUYV, 320, 240, 15}};
    struct motion_luma_mode chosen = {0};
    CHECK(motion_luma_choose(offered, 3, &chosen) && chosen.width == 640 && chosen.fps == 20);
}

static void test_a_camera_with_nothing_to_reduce_has_no_choice(void) {
    const struct motion_luma_mode offered[] = {{MJPEG, 640, 480, 30}, {MOTION_LUMA_YUYV, 848, 480, 30},
                                               {MOTION_LUMA_YUYV, 0, 480, 30}, {MOTION_LUMA_YUYV, 8000, 6000, 30}};
    struct motion_luma_mode chosen = {.width = 7};
    CHECK(!motion_luma_choose(offered, 4, &chosen) && chosen.width == 7);
    CHECK(!motion_luma_choose(offered, 0, &chosen) && !motion_luma_choose(NULL, 4, &chosen) && !motion_luma_choose(c922, 8, NULL));
    CHECK(!motion_luma_fits(NULL) && !motion_luma_fits(&offered[0]) && !motion_luma_fits(&offered[1]) && !motion_luma_fits(&offered[3]));
    CHECK(motion_luma_bytes(&offered[1]) == 0 && motion_luma_bytes(NULL) == 0 && motion_luma_bytes(&c922[5]) == 614400u);
}

/* A picture of `mode` whose luma is `level_of(x, y)` and whose chroma is a value no luma has. */
static uint8_t *picture_of(const struct motion_luma_mode *mode, uint8_t (*level_of)(uint32_t x, uint32_t y)) {
    uint8_t *yuyv = malloc(motion_luma_bytes(mode));
    for (uint32_t y = 0; yuyv != NULL && y < mode->height; y++) {
        for (uint32_t x = 0; x < mode->width; x++) {
            yuyv[(y * mode->width + x) * 2u] = level_of(x, y);
            yuyv[(y * mode->width + x) * 2u + 1u] = 255;
        }
    }
    return yuyv;
}

static uint8_t blocks_of_four(uint32_t x, uint32_t y) {
    return (uint8_t)((x / 4u + y / 4u * 7u) % 200u);
}

static uint8_t a_ramp_in_each_block(uint32_t x, uint32_t y) {
    return (uint8_t)(x % 4u * 10u + y % 4u * 40u); /* every second row of a block of four: rows of 0 to 30 and of 80 to 110: the mean is 55 */
}

static void test_a_picture_is_reduced_by_the_mean_of_each_block(void) {
    static uint8_t luma[MOTION_PIXELS];
    const struct motion_luma_mode vga = {MOTION_LUMA_YUYV, 640, 480, 30};
    uint8_t *flat = picture_of(&vga, blocks_of_four), *ramps = picture_of(&vga, a_ramp_in_each_block);
    CHECK(flat != NULL && ramps != NULL);
    CHECK(motion_luma_reduce(flat, motion_luma_bytes(&vga), &vga, luma));
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        CHECK(luma[i] == (i % MOTION_W + i / MOTION_W * 7u) % 200u); /* the chroma's 255 is in none of them */
    }
    CHECK(motion_luma_reduce(ramps, motion_luma_bytes(&vga), &vga, luma));
    CHECK(luma[0] == 55 && luma[MOTION_PIXELS / 2 + 17] == 55 && luma[MOTION_PIXELS - 1] == 55);
    free(flat);
    free(ramps);
}

static void test_other_sizes_are_reduced_too(void) {
    static uint8_t luma[MOTION_PIXELS];
    const struct motion_luma_mode same = {MOTION_LUMA_YUYV, 160, 120, 30}, wide = {MOTION_LUMA_YUYV, 1280, 720, 10};
    const struct motion_luma_mode half = {MOTION_LUMA_YUYV, 320, 240, 30};
    uint8_t *small = picture_of(&half, a_ramp_in_each_block);
    CHECK(small != NULL && motion_luma_reduce(small, motion_luma_bytes(&half), &half, luma));
    CHECK(luma[0] == (0 + 10 + 40 + 50) / 4); /* blocks of two: every sample is read */
    free(small);
    uint8_t *as_it_is = picture_of(&same, blocks_of_four), *large = picture_of(&wide, a_ramp_in_each_block);
    CHECK(as_it_is != NULL && large != NULL);
    CHECK(motion_luma_reduce(as_it_is, motion_luma_bytes(&same), &same, luma) && luma[5 * MOTION_W + 9] == blocks_of_four(9, 5));
    CHECK(motion_luma_reduce(large, motion_luma_bytes(&wide), &wide, luma)); /* blocks of eight by six, every second row */
    CHECK(luma[0] == (3 * 2 * (0 + 10 + 20 + 30) + 8 * (0 + 80 + 0)) / 24);
    free(as_it_is);
    free(large);
}

static void test_what_cannot_be_reduced_is_refused_and_nothing_written(void) {
    static uint8_t luma[MOTION_PIXELS], yuyv[160 * 120 * 2];
    const struct motion_luma_mode same = {MOTION_LUMA_YUYV, 160, 120, 30}, odd = {MOTION_LUMA_YUYV, 200, 120, 30};
    const struct motion_luma_mode jpeg = {MJPEG, 160, 120, 30};
    memset(luma, 0x5a, sizeof luma);
    CHECK(!motion_luma_reduce(NULL, sizeof yuyv, &same, luma) && !motion_luma_reduce(yuyv, sizeof yuyv, &same, NULL));
    CHECK(!motion_luma_reduce(yuyv, sizeof yuyv, NULL, luma) && !motion_luma_reduce(yuyv, sizeof yuyv - 1u, &same, luma));
    CHECK(!motion_luma_reduce(yuyv, 0, &same, luma) && !motion_luma_reduce(yuyv, sizeof yuyv, &odd, luma));
    CHECK(!motion_luma_reduce(yuyv, sizeof yuyv, &jpeg, luma));
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        CHECK(luma[i] == 0x5a);
    }
    CHECK(motion_luma_reduce(yuyv, sizeof yuyv + 100u, &same, luma) && luma[0] == 0); /* more bytes than needed are no harm */
}

int main(void) {
    test_the_smallest_fast_uncompressed_size_is_chosen();
    test_a_smaller_size_wins_when_it_is_fast_enough();
    test_the_fastest_is_chosen_when_none_is_fast_enough();
    test_a_camera_with_nothing_to_reduce_has_no_choice();
    test_a_picture_is_reduced_by_the_mean_of_each_block();
    test_other_sizes_are_reduced_too();
    test_what_cannot_be_reduced_is_refused_and_nothing_written();
    return failures;
}
