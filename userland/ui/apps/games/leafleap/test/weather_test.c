/* weather: the stages by height, their names, colours that turn from one
 * stage's into the next and stay inside both, and heights that are no
 * heights. */
#include "weather.h"

#include <limits.h>
#include <stdbool.h>
#include <string.h>

#include "check.h"

static bool same(struct weather_rgb a, struct weather_rgb b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static bool between(uint8_t value, uint8_t a, uint8_t b) {
    return value >= (a < b ? a : b) && value <= (a < b ? b : a);
}

static void test_the_stages_follow_each_other_by_height(void) {
    CHECK(weather_stage_at(0) == WEATHER_MEADOW && weather_stage_at(-5000) == WEATHER_MEADOW && weather_stage_at(INT_MIN) == WEATHER_MEADOW);
    for (uint32_t stage = 1; stage < WEATHER_STAGES; stage++) {
        int32_t start = weather_stage_start(stage);
        CHECK(start > weather_stage_start(stage - 1u));
        CHECK(weather_stage_at(start) == stage && weather_stage_at(start - 1) == stage - 1u);
    }
    CHECK(weather_stage_at(INT_MAX) == WEATHER_NIGHT_GARDEN); /* the last has no end */
    CHECK(weather_stage_start(WEATHER_STAGES + 7u) == weather_stage_start(WEATHER_NIGHT_GARDEN));
}

static void test_every_stage_has_its_own_name(void) {
    for (uint32_t stage = 0; stage < WEATHER_STAGES; stage++) {
        CHECK(weather_stage_name(stage) != NULL && strlen(weather_stage_name(stage)) > 4u);
        for (uint32_t other = 0; other < stage; other++) {
            CHECK(strcmp(weather_stage_name(stage), weather_stage_name(other)) != 0);
        }
    }
    CHECK(strcmp(weather_stage_name(0), "The Meadow") == 0);
    CHECK(strcmp(weather_stage_name(99), weather_stage_name(WEATHER_STAGES - 1u)) == 0);
}

static void test_a_stage_turns_out_of_the_one_below(void) {
    for (uint32_t stage = 1; stage < WEATHER_STAGES; stage++) {
        int32_t start = weather_stage_start(stage);
        struct weather_palette below = weather_palette_at(start - 1), own = weather_palette_at(start + WEATHER_TURN);
        struct weather_palette first = weather_palette_at(start), half = weather_palette_at(start + WEATHER_TURN / 2);
        CHECK(same(first.sky_high, below.sky_high) && same(first.leaf, below.leaf) && first.rain == below.rain);
        CHECK(between(half.sky_high.r, below.sky_high.r, own.sky_high.r) && between(half.sky_low.b, below.sky_low.b, own.sky_low.b));
        CHECK(between(half.stars, below.stars, own.stars) && between(half.rain, below.rain, own.rain) && between(half.sun, below.sun, own.sun));
        CHECK(!same(own.sky_high, below.sky_high)); /* a stage looks like no other */
        CHECK(same(weather_palette_at(start + WEATHER_TURN + 300).sky_low, own.sky_low));
    }
}

static void test_the_sky_is_what_the_stage_says(void) {
    CHECK(weather_palette_at(0).sun == 255 && weather_palette_at(0).stars == 0 && weather_palette_at(0).rain == 0);
    CHECK(weather_palette_at(weather_stage_start(WEATHER_RAIN) + WEATHER_TURN).rain == 255);
    CHECK(weather_palette_at(INT_MAX).stars == 255 && weather_palette_at(INT_MAX).sun == 0);
    CHECK(same(weather_palette_at(INT_MIN).sky_high, weather_palette_at(0).sky_high));
}

static void test_a_mix_stays_between_its_ends(void) {
    const struct weather_rgb black = {0, 0, 0}, colour = {200, 100, 50};
    CHECK(same(weather_mix(black, colour, 0), black) && same(weather_mix(black, colour, 256), colour));
    CHECK(same(weather_mix(black, colour, 128), (struct weather_rgb){100, 50, 25}));
    CHECK(same(weather_mix(colour, black, 64), (struct weather_rgb){150, 75, 38}));
    CHECK(same(weather_mix(black, colour, -40), black) && same(weather_mix(black, colour, 9000), colour));
}

int main(void) {
    test_the_stages_follow_each_other_by_height();
    test_every_stage_has_its_own_name();
    test_a_stage_turns_out_of_the_one_below();
    test_the_sky_is_what_the_stage_says();
    test_a_mix_stays_between_its_ends();
    return failures;
}
