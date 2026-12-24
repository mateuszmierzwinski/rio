#include "theme.h"

#include <math.h>
#include <string.h>

/* A moment of the day all seasons share: its sky, its light, its shade. */
struct moment {
    struct theme_rgb top, foot, glow;
    float light; /* how much of the land's own colour shows: 0 dark .. 1 day */
    float stars;
    struct theme_rgb shade;
};

enum { NIGHT, DAWN, DAY, GOLDEN, SUNSET, DUSK, MOMENTS };

static const struct moment moments[MOMENTS] = {
    [NIGHT] = {{10, 16, 44}, {30, 44, 92}, {196, 210, 255}, 0.16f, 1.0f, {26, 36, 72}},
    [DAWN] = {{112, 150, 214}, {255, 214, 150}, {255, 236, 170}, 0.62f, 0.0f, {255, 238, 196}},
    [DAY] = {{108, 172, 236}, {214, 234, 250}, {255, 255, 244}, 1.0f, 0.0f, {255, 255, 255}},
    [GOLDEN] = {{120, 162, 222}, {255, 222, 160}, {255, 226, 150}, 0.86f, 0.0f, {255, 236, 186}},
    [SUNSET] = {{96, 96, 176}, {255, 150, 136}, {255, 170, 120}, 0.55f, 0.0f, {255, 208, 216}},
    [DUSK] = {{44, 40, 108}, {160, 96, 168}, {226, 170, 220}, 0.30f, 0.45f, {150, 122, 196}},
};

/* What makes a season: its land, a tint over every sky, the shade of its
 * glass by day (Matt, 2026-12-24: green in spring, blue in summer, yellow
 * in fall, white in winter), and when its sun rises and sets (minutes of
 * the day). */
struct season {
    const char *word, *title;
    struct theme_rgb land, tint, shade;
    uint32_t sunrise, sunset;
};

static const struct season seasons[THEME_COUNT] = {
    [THEME_NONE] = {"", "", {150, 170, 190}, {255, 255, 255}, {255, 255, 255}, 360, 1080},
    [THEME_SPRING] = {"spring", "Spring Live Theme", {124, 196, 120}, {214, 240, 222}, {214, 244, 214}, 375, 1125},
    [THEME_SUMMER] = {"summer", "Summer Live Theme", {40, 150, 148}, {180, 226, 255}, {206, 230, 255}, 320, 1250},
    [THEME_FALL] = {"fall", "Fall Live Theme", {206, 124, 58}, {250, 226, 196}, {255, 238, 190}, 400, 1085},
    [THEME_WINTER] = {"winter", "Winter Live Theme", {226, 236, 246}, {222, 232, 246}, {255, 255, 255}, 450, 990},
};

/* When each moment is at its fullest, by the season's sun; night twice, so
 * that it lasts from one to the other. In order through the day. */
struct stop {
    int32_t minute;
    int moment;
};

#define STOPS 8

static void stops_of(const struct season *s, struct stop out[STOPS]) {
    int32_t rise = (int32_t)s->sunrise, set = (int32_t)s->sunset;
    out[0] = (struct stop){rise - 70, NIGHT};
    out[1] = (struct stop){rise, DAWN};
    out[2] = (struct stop){rise + 100, DAY};
    out[3] = (struct stop){set - 130, DAY};
    out[4] = (struct stop){set - 50, GOLDEN};
    out[5] = (struct stop){set, SUNSET};
    out[6] = (struct stop){set + 40, DUSK};
    out[7] = (struct stop){set + 100, NIGHT};
}

static uint8_t mix8(uint8_t a, uint8_t b, float t) {
    float v = (float)a + ((float)b - (float)a) * t;
    return (uint8_t)(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v + 0.5f));
}

static struct theme_rgb mix(struct theme_rgb a, struct theme_rgb b, float t) {
    return (struct theme_rgb){mix8(a.r, b.r, t), mix8(a.g, b.g, t), mix8(a.b, b.b, t)};
}

static struct moment between(const struct moment *a, const struct moment *b, float t) {
    return (struct moment){mix(a->top, b->top, t), mix(a->foot, b->foot, t), mix(a->glow, b->glow, t),
                           a->light + (b->light - a->light) * t, a->stars + (b->stars - a->stars) * t,
                           mix(a->shade, b->shade, t)};
}

/* The moment a minute falls in: the stop before it and the one after,
 * mixed by how far it is between them; before the first and after the last
 * it is night. */
static struct moment moment_at(const struct season *s, int32_t minute) {
    struct stop stop[STOPS];
    stops_of(s, stop);
    for (int i = 0; i + 1 < STOPS; i++) {
        if (minute >= stop[i].minute && minute < stop[i + 1].minute) {
            float t = (float)(minute - stop[i].minute) / (float)(stop[i + 1].minute - stop[i].minute);
            return between(&moments[stop[i].moment], &moments[stop[i + 1].moment], t);
        }
    }
    return moments[NIGHT];
}

/* Where the light stands: the sun on its arc from the left at sunrise to
 * the right at sunset, low at both and high at noon; by night the moon,
 * still, up on the right. */
static void place_the_light(const struct season *s, int32_t minute, struct theme_look *look) {
    float along = (float)(minute - (int32_t)s->sunrise) / (float)(s->sunset - s->sunrise);
    if (along < -0.08f || along > 1.08f) {
        look->glow_x = 0.76f, look->glow_y = 0.22f;
        return;
    }
    look->glow_x = 0.12f + 0.76f * along;
    look->glow_y = 0.78f - 0.56f * sinf(3.14159265f * (along < 0.0f ? 0.0f : (along > 1.0f ? 1.0f : along)));
}

/* The season's shade under the moment's: each colour of one scaled by the
 * other's, so that white leaves the other as it is. */
static struct theme_rgb shaded(struct theme_rgb season, struct theme_rgb moment) {
    return (struct theme_rgb){(uint8_t)(season.r * moment.r / 255), (uint8_t)(season.g * moment.g / 255),
                              (uint8_t)(season.b * moment.b / 255)};
}

static bool is_dark(struct theme_rgb c) {
    return (uint32_t)c.r * 3u + (uint32_t)c.g * 6u + (uint32_t)c.b < 1300u; /* its lightness under about half */
}

const char *theme_word(enum theme t) {
    return t > THEME_NONE && t < THEME_COUNT ? seasons[t].word : "";
}

const char *theme_title(enum theme t) {
    return t > THEME_NONE && t < THEME_COUNT ? seasons[t].title : "";
}

enum theme theme_named(const char *word) {
    for (int t = THEME_SPRING; word != NULL && t < THEME_COUNT; t++) {
        if (strcmp(word, seasons[t].word) == 0) {
            return (enum theme)t;
        }
    }
    return THEME_NONE;
}

struct theme_look theme_look_at(enum theme t, uint32_t minute) {
    const struct season *s = &seasons[t > THEME_NONE && t < THEME_COUNT ? t : THEME_NONE];
    int32_t at = (int32_t)(minute % THEME_DAY_MINUTES);
    struct moment m = s == &seasons[THEME_NONE] ? moments[DAY] : moment_at(s, at);
    struct theme_look look = {.sky_top = mix(m.top, s->tint, 0.16f), .sky_foot = mix(m.foot, s->tint, 0.16f),
                              .glow = m.glow, .stars = m.stars, .shade = shaded(s->shade, m.shade)};
    struct theme_rgb lit = {mix8(0, s->land.r, m.light), mix8(0, s->land.g, m.light), mix8(0, s->land.b, m.light)};
    look.land = mix(lit, m.foot, 0.22f);
    look.dark = is_dark(look.shade);
    place_the_light(s, at, &look);
    return look;
}
