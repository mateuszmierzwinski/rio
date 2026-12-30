/* adjust: settings that ask for nothing change nothing, exactly; settings at
 * and past their ends keep every channel within 0..255; a few values worked
 * out by hand between; alpha is never touched; only what the selection
 * covers changes. */
#include "adjust.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

static uint32_t adjusted(uint32_t kind, int32_t a, int32_t b, int32_t c, uint32_t pixel) {
    struct adjust adjust = {kind, {a, b, c}};
    struct adjust_plan plan = adjust_plan_of(&adjust);
    return adjust_pixel(&plan, pixel);
}

/* Whether an adjustment gives back every grey, a spread of colours and every alpha as they were. */
static bool changes_nothing(uint32_t kind, int32_t a, int32_t b, int32_t c) {
    bool same = true;
    for (uint32_t v = 0; v < 256u; v++) {
        uint32_t grey = 0xff000000u | v << 16 | v << 8 | v, colour = v << 24 | v << 16 | ((v * 7u) & 0xffu) << 8 | (255u - v);
        same = same && adjusted(kind, a, b, c, grey) == grey && adjusted(kind, a, b, c, colour) == colour;
    }
    return same;
}

static void test_asking_for_nothing_changes_nothing(void) {
    CHECK(changes_nothing(ADJUST_BRIGHTNESS_CONTRAST, 0, 0, 0));
    CHECK(changes_nothing(ADJUST_HUE_SATURATION, 0, 0, 0));
    CHECK(changes_nothing(ADJUST_LEVELS, 0, 255, 100));
    CHECK(changes_nothing(ADJUSTS, 5, 5, 5) && changes_nothing(999, 5, 5, 5)); /* what is no adjustment does nothing */
}

static void test_brightness_and_contrast(void) {
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 20, 0, 0, 0xff640a00u) == 0xff973d33u); /* + 51 */
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 100, 0, 0, 0x80000000u) == 0x80ffffffu);
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, -100, 0, 0, 0x80ffffffu) == 0x80000000u);
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 0, 50, 0, 0xff80c040u) == 0xff80ff00u); /* twice as far from 128 */
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 0, -50, 0, 0xff80c040u) == 0xff80a060u); /* half as far */
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 0, 100, 0, 0xff7f8081u) == 0xff00ffffu); /* all the way: black or white */
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 0, -100, 0, 0xff00ff37u) == 0xff808080u);
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, 5000, 0, 0, 0xff000000u) == 0xffffffffu); /* past the end is the end */
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, -5000, 9000, 0, 0xffffffffu) == 0xff000000u);
    CHECK(adjusted(ADJUST_BRIGHTNESS_CONTRAST, INT32_MIN, INT32_MAX, 0, 0xff808080u) == 0xff000000u);
}

static void test_invert_and_desaturate(void) {
    CHECK(adjusted(ADJUST_INVERT, 0, 0, 0, 0xff102030u) == 0xffefdfcfu);
    CHECK(adjusted(ADJUST_INVERT, 9, 9, 9, 0x40000000u) == 0x40ffffffu); /* settings it has none of are not looked at */
    CHECK(adjusted(ADJUST_INVERT, 0, 0, 0, adjusted(ADJUST_INVERT, 0, 0, 0, 0x12345678u)) == 0x12345678u);
    CHECK(adjusted(ADJUST_DESATURATE, 0, 0, 0, 0xffffffffu) == 0xffffffffu);
    CHECK(adjusted(ADJUST_DESATURATE, 0, 0, 0, 0xff000000u) == 0xff000000u);
    CHECK(adjusted(ADJUST_DESATURATE, 0, 0, 0, 0x55777777u) == 0x55777777u); /* a grey stays that grey */
    CHECK(adjusted(ADJUST_DESATURATE, 0, 0, 0, 0xffff0000u) == 0xff4d4d4du); /* red weighs 77 of 256 */
    CHECK(adjusted(ADJUST_DESATURATE, 0, 0, 0, 0xff00ff00u) == 0xff959595u); /* green 150: 149.4 */
    CHECK(adjusted(ADJUST_DESATURATE, 0, 0, 0, 0xff0000ffu) == 0xff1d1d1du); /* blue 29 */
}

static void test_hue_and_saturation(void) {
    CHECK(adjusted(ADJUST_HUE_SATURATION, 180, 0, 0, 0xffff0000u) == 0xff00ffffu); /* red half round: cyan */
    CHECK(adjusted(ADJUST_HUE_SATURATION, -180, 0, 0, 0xffff0000u) == 0xff00ffffu);
    CHECK(adjusted(ADJUST_HUE_SATURATION, 120, 0, 0, 0xffff0000u) == 0xff00ff00u); /* a third round: green */
    CHECK(adjusted(ADJUST_HUE_SATURATION, -120, 0, 0, 0xffff0000u) == 0xff0000ffu);
    CHECK(adjusted(ADJUST_HUE_SATURATION, 90, 0, 0, 0x33808080u) == 0x33808080u); /* a grey has no hue to turn */
    CHECK(adjusted(ADJUST_HUE_SATURATION, 0, -100, 0, 0xffff0000u) == 0xff808080u); /* no colour left: its lightness */
    CHECK(adjusted(ADJUST_HUE_SATURATION, 0, 100, 0, 0xffbf4040u) == 0xffff0000u);  /* all the colour it can have */
    CHECK(adjusted(ADJUST_HUE_SATURATION, 0, 0, 100, 0x80123456u) == 0x80ffffffu);
    CHECK(adjusted(ADJUST_HUE_SATURATION, 0, 0, -100, 0x80123456u) == 0x80000000u);
    CHECK(adjusted(ADJUST_HUE_SATURATION, 99999, 99999, 99999, 0xff123456u) == 0xffffffffu); /* past the ends: the ends */
    CHECK(adjusted(ADJUST_HUE_SATURATION, INT32_MIN, INT32_MIN, INT32_MIN, 0xff123456u) == 0xff000000u);
}

static void test_levels(void) {
    CHECK(adjusted(ADJUST_LEVELS, 100, 255, 100, 0xff006496u) == 0xff000052u); /* at and under black: 0; 150 -> 255 x 50 / 155 = 82.3 */
    CHECK(adjusted(ADJUST_LEVELS, 0, 100, 100, 0xff326496u) == 0xff80ffffu);   /* at and over white: 255; 50 -> half */
    CHECK(adjusted(ADJUST_LEVELS, 0, 255, 200, 0xff400000u) == 0xff800000u);   /* gamma 2: 255 x sqrt(64 / 255) = 127.7 */
    CHECK(adjusted(ADJUST_LEVELS, 0, 255, 50, 0xff800000u) == 0xff400000u);    /* gamma 1/2: 255 x (128/255)^2 = 64.3 */
    CHECK(adjusted(ADJUST_LEVELS, 0, 255, 500, 0xff00ff00u) == 0xff00ff00u);   /* the ends stay the ends at any gamma */
    CHECK(adjusted(ADJUST_LEVELS, 200, 100, 100, 0xffc8c9c7u) == 0xff00ff00u); /* white at or under black: one above it */
    CHECK(adjusted(ADJUST_LEVELS, 254, 255, 100, 0xfffeff00u) == 0xff00ff00u);
    CHECK(adjusted(ADJUST_LEVELS, -50, 900, 0, 0xff808080u) == adjusted(ADJUST_LEVELS, 0, 255, 10, 0xff808080u));
    CHECK(adjusted(ADJUST_LEVELS, INT32_MAX, INT32_MIN, INT32_MAX, 0x80808080u) >> 24 == 0x80u);
}

static void test_names_and_settings(void) {
    uint32_t count = 99;
    const struct adjust_setting *setting = adjust_settings(ADJUST_LEVELS, &count);
    CHECK(count == 3 && setting != NULL && strcmp(setting[1].label, "White point") == 0);
    CHECK(setting != NULL && setting[1].least == 1 && setting[1].most == 255 && setting[1].start == 255 && setting[2].start == 100);
    CHECK(adjust_settings(ADJUST_BRIGHTNESS_CONTRAST, &count) != NULL && count == 2);
    CHECK(adjust_settings(ADJUST_HUE_SATURATION, &count) != NULL && count == 3);
    CHECK(adjust_settings(ADJUST_INVERT, &count) == NULL && count == 0);
    CHECK(adjust_settings(ADJUSTS, &count) == NULL && count == 0);
    CHECK(strcmp(adjust_name(ADJUST_LEVELS), "Levels") == 0 && adjust_name(ADJUSTS)[0] == '\0');
    for (uint32_t kind = 0; kind < ADJUSTS; kind++) {
        CHECK(adjust_name(kind)[0] != '\0');
    }
}

static void test_only_what_the_selection_covers(void) {
    uint32_t before[12], px[12];
    struct selection s;
    struct adjust invert = {.kind = ADJUST_INVERT};
    for (uint32_t i = 0; i < 12u; i++) {
        before[i] = 0xff000000u, px[i] = 0x11111111u;
    }
    CHECK(select_begin(&s, 4, 3) && select_rect(&s, (struct draw_point){1, 0}, (struct draw_point){1, 2}, SELECT_REPLACE));
    adjust_apply(px, before, 4, &s, (struct canvas_rect){0, 1, 4, 2}, &invert);
    CHECK(px[1] == 0x11111111u); /* selected, but not in the part asked for: not written */
    CHECK(px[4] == 0xff000000u && px[5] == 0xffffffffu && px[6] == 0xff000000u && px[9] == 0xffffffffu);
    select_none(&s);
    adjust_apply(px, before, 4, &s, (struct canvas_rect){0, 0, 4, 3}, &invert);
    CHECK(px[0] == 0xffffffffu && px[11] == 0xffffffffu); /* nothing selected: all of it */
    adjust_apply(px, before, 4, &s, (struct canvas_rect){0, 0, 0, 0}, &invert);
    select_end(&s);
}

int main(void) {
    RUN(test_asking_for_nothing_changes_nothing);
    RUN(test_brightness_and_contrast);
    RUN(test_invert_and_desaturate);
    RUN(test_hue_and_saturation);
    RUN(test_levels);
    RUN(test_names_and_settings);
    RUN(test_only_what_the_selection_covers);
    return check_failures != 0;
}
