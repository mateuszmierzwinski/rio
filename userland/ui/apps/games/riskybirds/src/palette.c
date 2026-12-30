#include "palette.h"

#include "lore.h"

#define SET 330 /* a height below the field: where the sun and the moon are when they are not up */

static const struct palette stages[LORE_STAGES] = {
    [LORE_HOME_MARSH] = {
        .colour = {{88, 84, 142}, {232, 142, 122}, {255, 204, 138}, {206, 130, 124}, {92, 72, 118}, {156, 106, 130},
                   {92, 66, 102}, {255, 188, 160}, {140, 104, 140}, {100, 74, 118}, {255, 230, 204}, {58, 44, 70},
                   {250, 240, 232}, {46, 38, 64}, {255, 232, 176}, {236, 240, 255}, {255, 244, 230}},
        .amount = {0, 70, 0, 255, 132, 246, 560, SET},
    },
    [LORE_OPEN_WATER] = {
        .colour = {{30, 40, 92}, {92, 104, 160}, {214, 156, 158}, {84, 98, 150}, {30, 40, 84}, {66, 78, 128},
                   {40, 50, 94}, {124, 130, 180}, {84, 100, 156}, {52, 64, 116}, {220, 228, 248}, {28, 34, 68},
                   {240, 242, 250}, {22, 28, 60}, {255, 200, 150}, {236, 240, 255}, {232, 238, 255}},
        .amount = {150, 90, 0, 0, 96, SET, 560, SET},
    },
    [LORE_STORM_FRONT] = {
        .colour = {{34, 44, 62}, {84, 102, 116}, {176, 188, 180}, {70, 90, 102}, {24, 36, 50}, {62, 70, 88},
                   {38, 44, 58}, {56, 62, 82}, {92, 110, 124}, {50, 62, 78}, {222, 230, 234}, {26, 30, 42},
                   {236, 240, 244}, {20, 24, 36}, {255, 200, 150}, {236, 240, 255}, {226, 232, 240}},
        .amount = {0, 255, 255, 0, 96, SET, 500, SET},
    },
    [LORE_MOON_ROAD] = {
        .colour = {{10, 14, 42}, {34, 46, 98}, {74, 94, 150}, {30, 44, 92}, {8, 12, 38}, {26, 36, 78},
                   {14, 18, 48}, {56, 68, 118}, {58, 78, 138}, {24, 34, 80}, {206, 220, 255}, {10, 12, 34},
                   {232, 238, 255}, {16, 20, 50}, {255, 214, 160}, {238, 242, 255}, {220, 230, 255}},
        .amount = {255, 60, 0, 0, 590, SET, 452, 62},
    },
    [LORE_MORNING_SHORE] = {
        .colour = {{80, 112, 176}, {240, 170, 150}, {255, 224, 170}, {232, 176, 152}, {104, 112, 158}, {160, 132, 150},
                   {96, 84, 112}, {255, 216, 194}, {172, 152, 178}, {104, 100, 146}, {255, 246, 228}, {66, 56, 82},
                   {255, 250, 240}, {52, 46, 76}, {255, 244, 204}, {226, 232, 250}, {255, 248, 236}},
        .amount = {30, 80, 0, 60, 560, 226, 120, SET},
    },
};

int32_t palette_between(int32_t from, int32_t to, int32_t share) {
    share = share < 0 ? 0 : (share > LORE_SHARE_WHOLE ? LORE_SHARE_WHOLE : share);
    return from + (to - from) * share / LORE_SHARE_WHOLE;
}

struct palette_rgb palette_mix(struct palette_rgb from, struct palette_rgb to, int32_t share) {
    return (struct palette_rgb){(uint8_t)palette_between(from.r, to.r, share), (uint8_t)palette_between(from.g, to.g, share),
                                (uint8_t)palette_between(from.b, to.b, share)};
}

const struct palette *palette_of_stage(uint32_t stage) {
    return &stages[stage < LORE_STAGES ? stage : LORE_STAGES - 1u];
}

struct palette palette_blend(const struct palette *from, const struct palette *to, int32_t share) {
    struct palette mixed;
    for (uint32_t i = 0; i < PALETTE_COLOURS; i++) {
        mixed.colour[i] = palette_mix(from->colour[i], to->colour[i], share);
    }
    for (uint32_t i = 0; i < PALETTE_AMOUNTS; i++) {
        mixed.amount[i] = (int16_t)palette_between(from->amount[i], to->amount[i], share);
    }
    return mixed;
}

struct palette palette_turning(uint32_t stage, int32_t share) {
    const struct palette *now = palette_of_stage(stage);
    return palette_blend(stage == 0 ? now : palette_of_stage(stage - 1u), now, share);
}
