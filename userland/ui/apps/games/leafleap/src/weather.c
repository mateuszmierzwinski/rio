#include "weather.h"

#include <stddef.h>

struct stage {
    const char *name;
    int32_t start;
    struct weather_palette palette;
};

static const struct stage stages[WEATHER_STAGES] = {
    {"The Meadow", 0,
     {{96, 178, 240}, {206, 234, 250}, {255, 255, 255}, {70, 150, 62}, {86, 176, 70}, {238, 244, 250}, 0, 0, 255}},
    {"The Treetops", 1500,
     {{58, 140, 226}, {160, 212, 246}, {250, 252, 255}, {62, 142, 66}, {74, 168, 78}, {226, 238, 250}, 0, 0, 255}},
    {"The Rain Clouds", 3600,
     {{92, 104, 128}, {150, 160, 178}, {196, 202, 214}, {56, 118, 70}, {70, 140, 84}, {200, 206, 218}, 0, 255, 0}},
    {"Above the Clouds", 6200,
     {{250, 150, 96}, {255, 214, 160}, {255, 236, 220}, {66, 128, 60}, {96, 160, 66}, {255, 226, 206}, 0, 0, 200}},
    {"The Evening Star", 9400,
     {{58, 44, 110}, {196, 110, 150}, {150, 120, 170}, {50, 104, 78}, {70, 132, 98}, {170, 140, 190}, 110, 0, 0}},
    {"The Night Garden", 13200,
     {{10, 14, 46}, {36, 46, 104}, {70, 84, 140}, {40, 100, 96}, {60, 136, 128}, {90, 104, 170}, 255, 0, 0}},
};

int32_t weather_stage_start(uint32_t stage) {
    return stages[stage < WEATHER_STAGES ? stage : WEATHER_STAGES - 1u].start;
}

uint32_t weather_stage_at(int32_t height) {
    uint32_t stage = 0;
    while (stage + 1u < WEATHER_STAGES && height >= stages[stage + 1u].start) {
        stage++;
    }
    return stage;
}

const char *weather_stage_name(uint32_t stage) {
    return stages[stage < WEATHER_STAGES ? stage : WEATHER_STAGES - 1u].name;
}

static uint8_t mix(uint8_t from, uint8_t to, int32_t part) {
    return (uint8_t)(from + ((int32_t)to - (int32_t)from) * part / 256);
}

struct weather_rgb weather_mix(struct weather_rgb from, struct weather_rgb to, int32_t part) {
    part = part < 0 ? 0 : (part > 256 ? 256 : part);
    return (struct weather_rgb){mix(from.r, to.r, part), mix(from.g, to.g, part), mix(from.b, to.b, part)};
}

/* A whole palette `part` 256ths of the way from one to another. */
static struct weather_palette palette_between(const struct weather_palette *from, const struct weather_palette *to, int32_t part) {
    return (struct weather_palette){
        .sky_high = weather_mix(from->sky_high, to->sky_high, part),
        .sky_low = weather_mix(from->sky_low, to->sky_low, part),
        .cloud = weather_mix(from->cloud, to->cloud, part),
        .stalk = weather_mix(from->stalk, to->stalk, part),
        .leaf = weather_mix(from->leaf, to->leaf, part),
        .mist = weather_mix(from->mist, to->mist, part),
        .stars = mix(from->stars, to->stars, part),
        .rain = mix(from->rain, to->rain, part),
        .sun = mix(from->sun, to->sun, part),
    };
}

struct weather_palette weather_palette_at(int32_t height) {
    uint32_t stage = weather_stage_at(height);
    int32_t into = height - stages[stage].start;
    if (stage == 0 || into >= WEATHER_TURN) {
        return stages[stage].palette;
    }
    return palette_between(&stages[stage - 1u].palette, &stages[stage].palette, into * 256 / WEATHER_TURN);
}
