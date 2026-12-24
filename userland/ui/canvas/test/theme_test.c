/* The live themes' looks through a day (theme.h). */
#include <string.h>

#include "check.h"
#include "theme.h"

static uint32_t light(struct theme_rgb c) {
    return (uint32_t)c.r + c.g + c.b;
}

static void test_names(void) {
    CHECK(theme_named("spring") == THEME_SPRING && theme_named("winter") == THEME_WINTER && theme_named("fall") == THEME_FALL);
    CHECK(theme_named("") == THEME_NONE && theme_named(NULL) == THEME_NONE && theme_named("Spring") == THEME_NONE);
    CHECK(theme_named("springs") == THEME_NONE && theme_named("autumn") == THEME_NONE);
    CHECK(strcmp(theme_title(THEME_SUMMER), "Summer Live Theme") == 0 && strcmp(theme_word(THEME_SUMMER), "summer") == 0);
    CHECK(theme_title(THEME_NONE)[0] == '\0' && theme_word(THEME_COUNT)[0] == '\0' && theme_title((enum theme)99)[0] == '\0');
    for (int t = THEME_SPRING; t < THEME_COUNT; t++) {
        CHECK(theme_named(theme_word((enum theme)t)) == (enum theme)t && strlen(theme_word((enum theme)t)) < THEME_NAME_ROOM);
    }
}

/* The day Matt described: white glass by day, yellowish at sunrise, pink
 * then purple at sunset, dark blue at night, and dark only then. */
static void test_a_day_of_shades(void) {
    for (int t = THEME_SPRING; t < THEME_COUNT; t++) {
        struct theme_look noon = theme_look_at((enum theme)t, 12 * 60), night = theme_look_at((enum theme)t, 1 * 60);
        struct theme_look late = theme_look_at((enum theme)t, 23 * 60 + 30);
        CHECK(noon.shade.r > 200 && noon.shade.g > 220 && noon.shade.b > 180 && !noon.dark && noon.stars == 0.0f);
        CHECK(night.dark && late.dark && night.shade.b > night.shade.r && night.stars == 1.0f);
        CHECK(light(night.sky_top) < light(noon.sky_top) && light(night.land) < light(noon.land));
        CHECK(noon.glow_y < 0.35f && noon.glow_x > 0.3f && noon.glow_x < 0.7f); /* the sun is high, about the middle */
    }
    struct theme_look rise = theme_look_at(THEME_SPRING, 375), set = theme_look_at(THEME_SPRING, 1125);
    struct theme_look dusk = theme_look_at(THEME_SPRING, 1125 + 40);
    struct theme_look wrise = theme_look_at(THEME_WINTER, 450), wset = theme_look_at(THEME_WINTER, 990);
    struct theme_look wdusk = theme_look_at(THEME_WINTER, 990 + 40);
    CHECK(!rise.dark && rise.shade.r > rise.shade.b && rise.shade.g > rise.shade.b);  /* yellowish, in every season */
    CHECK(!wrise.dark && wrise.shade.r > wrise.shade.g && wrise.shade.g > wrise.shade.b);
    CHECK(!wset.dark && wset.shade.r > wset.shade.g && wset.shade.b > wset.shade.g);  /* pinkish, on winter's white */
    CHECK(!set.dark && set.shade.r > set.shade.b);
    CHECK(wdusk.shade.b > wdusk.shade.r && wdusk.shade.r > wdusk.shade.g);            /* purple */
    CHECK(dusk.shade.b > dusk.shade.r);
    CHECK(rise.glow_x < 0.2f && set.glow_x > 0.8f && rise.glow_y > 0.7f);            /* the sun low, left then right */
}

/* The seasons differ: their land, their glass by day (green, blue, yellow,
 * white), and when their night ends. */
static void test_the_seasons_differ(void) {
    struct theme_look spring = theme_look_at(THEME_SPRING, 720), fall = theme_look_at(THEME_FALL, 720);
    struct theme_look summer = theme_look_at(THEME_SUMMER, 720), winter = theme_look_at(THEME_WINTER, 720);
    CHECK(spring.shade.g > spring.shade.r && spring.shade.g > spring.shade.b);
    CHECK(summer.shade.b > summer.shade.g && summer.shade.g > summer.shade.r);
    CHECK(fall.shade.r > fall.shade.g && fall.shade.g > fall.shade.b);
    CHECK(winter.shade.r == 255 && winter.shade.g == 255 && winter.shade.b == 255);
    CHECK(spring.land.g > spring.land.r && fall.land.r > fall.land.g);
    CHECK(!theme_look_at(THEME_SUMMER, 6 * 60).dark && theme_look_at(THEME_WINTER, 6 * 60).dark);
    CHECK(theme_look_at(THEME_WINTER, 17 * 60 + 30).dark && !theme_look_at(THEME_SUMMER, 17 * 60 + 30).dark);
}

/* A look drifts: from one minute to the next no colour jumps; a day later
 * it is the same; no theme and nonsense are plain day. */
static void test_it_drifts_and_wraps(void) {
    for (int t = THEME_SPRING; t < THEME_COUNT; t++) {
        for (uint32_t m = 0; m < THEME_DAY_MINUTES; m++) {
            struct theme_look a = theme_look_at((enum theme)t, m), b = theme_look_at((enum theme)t, m + 1u);
            int d = (int)a.shade.r - (int)b.shade.r, e = (int)a.sky_foot.g - (int)b.sky_foot.g;
            CHECK(d > -8 && d < 8 && e > -8 && e < 8);
            CHECK(a.glow_x >= 0.0f && a.glow_x <= 1.0f && a.glow_y >= 0.0f && a.glow_y <= 1.0f && a.stars >= 0.0f && a.stars <= 1.0f);
        }
    }
    struct theme_look a = theme_look_at(THEME_FALL, 500), b = theme_look_at(THEME_FALL, 500 + 3 * THEME_DAY_MINUTES);
    CHECK(memcmp(&a.shade, &b.shade, sizeof a.shade) == 0 && a.dark == b.dark);
    struct theme_look none = theme_look_at(THEME_NONE, 60), junk = theme_look_at((enum theme)-3, 0xffffffffu);
    CHECK(!none.dark && none.shade.r == 255 && none.shade.b == 255 && !junk.dark && junk.shade.g == 255);
}

int main(void) {
    RUN(test_names);
    RUN(test_a_day_of_shades);
    RUN(test_the_seasons_differ);
    RUN(test_it_drifts_and_wraps);
    return check_failures != 0;
}
