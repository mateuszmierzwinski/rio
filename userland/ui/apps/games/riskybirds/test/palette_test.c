/* palette: a number and a colour between two, a stage's palette, the blend of two, a stage turning out of the one before. */
#include "palette.h"

#include <stdbool.h>
#include <string.h>

#include "check.h"
#include "lore.h"

static bool same_rgb(struct palette_rgb a, struct palette_rgb b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static bool same_palette(const struct palette *a, const struct palette *b) {
    for (uint32_t i = 0; i < PALETTE_COLOURS; i++) {
        if (!same_rgb(a->colour[i], b->colour[i])) {
            return false;
        }
    }
    return memcmp(a->amount, b->amount, sizeof a->amount) == 0;
}

static void test_a_number_between_two(void) {
    CHECK(palette_between(10, 20, 0) == 10 && palette_between(10, 20, 256) == 20 && palette_between(10, 20, 128) == 15);
    CHECK(palette_between(20, 10, 128) == 15 && palette_between(-100, 100, 64) == -50);
    CHECK(palette_between(7, 7, 99) == 7);
}

static void test_a_share_out_of_bounds_is_an_end(void) {
    CHECK(palette_between(10, 20, -5) == 10 && palette_between(10, 20, 9999) == 20);
    CHECK(palette_between(330, 62, INT32_MAX) == 62 && palette_between(330, 62, INT32_MIN) == 330);
}

static void test_a_colour_between_two(void) {
    const struct palette_rgb black = {0, 0, 0}, white = {255, 255, 255}, red = {200, 10, 30};
    CHECK(same_rgb(palette_mix(black, white, 0), black) && same_rgb(palette_mix(black, white, 256), white));
    CHECK(palette_mix(black, white, 128).g == 127 && palette_mix(white, black, 128).g == 128);
    CHECK(same_rgb(palette_mix(red, red, 77), red));
    CHECK(same_rgb(palette_mix(black, white, -1), black) && same_rgb(palette_mix(black, white, 1000), white));
}

static void test_every_stage_has_a_palette_of_its_own(void) {
    for (uint32_t stage = 1; stage < LORE_STAGES; stage++) {
        CHECK(!same_palette(palette_of_stage(stage), palette_of_stage(stage - 1u)));
    }
    CHECK(palette_of_stage(99) == palette_of_stage(LORE_STAGES - 1u));
}

/* Whatever the sky, a bird's body is paler than its flight feathers by a wide margin: it reads on any of them. */
static void test_a_bird_reads_in_every_stage(void) {
    for (uint32_t stage = 0; stage < LORE_STAGES; stage++) {
        const struct palette *pal = palette_of_stage(stage);
        CHECK(pal->colour[PALETTE_BODY].g > pal->colour[PALETTE_WING].g + 150);
        CHECK(pal->amount[PALETTE_STARS] >= 0 && pal->amount[PALETTE_STARS] <= 255);
        CHECK(pal->amount[PALETTE_RAIN] >= 0 && pal->amount[PALETTE_RAIN] <= 255);
    }
}

static void test_a_blend_runs_from_one_to_the_other(void) {
    const struct palette *dusk = palette_of_stage(LORE_HOME_MARSH), *night = palette_of_stage(LORE_MOON_ROAD);
    struct palette at_dusk = palette_blend(dusk, night, 0), at_night = palette_blend(dusk, night, 256);
    struct palette half = palette_blend(dusk, night, 128);
    CHECK(same_palette(&at_dusk, dusk) && same_palette(&at_night, night));
    CHECK(half.amount[PALETTE_STARS] == 127 && half.amount[PALETTE_FIREFLIES] == 128);
    CHECK(half.colour[PALETTE_SKY_TOP].r < dusk->colour[PALETTE_SKY_TOP].r && half.colour[PALETTE_SKY_TOP].r > night->colour[PALETTE_SKY_TOP].r);
}

static void test_a_blend_past_its_ends_stays_at_them(void) {
    const struct palette *dusk = palette_of_stage(LORE_HOME_MARSH), *night = palette_of_stage(LORE_MOON_ROAD);
    struct palette before = palette_blend(dusk, night, -40), after = palette_blend(dusk, night, 4000);
    CHECK(same_palette(&before, dusk) && same_palette(&after, night));
}

static void test_a_stage_turns_out_of_the_one_before(void) {
    struct palette begun = palette_turning(LORE_OPEN_WATER, 0), whole = palette_turning(LORE_OPEN_WATER, LORE_SHARE_WHOLE);
    struct palette first = palette_turning(LORE_HOME_MARSH, 0), past = palette_turning(99, LORE_SHARE_WHOLE);
    CHECK(same_palette(&begun, palette_of_stage(LORE_HOME_MARSH)) && same_palette(&whole, palette_of_stage(LORE_OPEN_WATER)));
    CHECK(same_palette(&first, palette_of_stage(LORE_HOME_MARSH))); /* nothing before the first: it is itself */
    CHECK(same_palette(&past, palette_of_stage(LORE_STAGES - 1u)));
}

/* The sun is up at dusk and at first light and set between; the moon is up on the moon road only. */
static void test_the_sun_and_the_moon_keep_the_story(void) {
    const int16_t water = 270;
    CHECK(palette_of_stage(LORE_HOME_MARSH)->amount[PALETTE_SUN_Y] < water && palette_of_stage(LORE_MORNING_SHORE)->amount[PALETTE_SUN_Y] < water);
    CHECK(palette_of_stage(LORE_OPEN_WATER)->amount[PALETTE_SUN_Y] > water && palette_of_stage(LORE_MOON_ROAD)->amount[PALETTE_SUN_Y] > water);
    CHECK(palette_of_stage(LORE_MOON_ROAD)->amount[PALETTE_MOON_Y] < water && palette_of_stage(LORE_STORM_FRONT)->amount[PALETTE_MOON_Y] > water);
    CHECK(palette_of_stage(LORE_HOME_MARSH)->amount[PALETTE_SUN_X] < 320 && palette_of_stage(LORE_MORNING_SHORE)->amount[PALETTE_SUN_X] > 320);
}

int main(void) {
    test_a_number_between_two();
    test_a_share_out_of_bounds_is_an_end();
    test_a_colour_between_two();
    test_every_stage_has_a_palette_of_its_own();
    test_a_bird_reads_in_every_stage();
    test_a_blend_runs_from_one_to_the_other();
    test_a_blend_past_its_ends_stays_at_them();
    test_a_stage_turns_out_of_the_one_before();
    test_the_sun_and_the_moon_keep_the_story();
    return failures;
}
