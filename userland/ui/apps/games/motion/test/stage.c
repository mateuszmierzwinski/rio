#include "stage.h"

#define PLAYER_LEVEL 150

/* The player's clothes (and the small thing's sides) at a sample counted from their own corner: patches four samples a side, so that
 * the kit can tell which way they moved, as it can of anybody who is not one flat colour. */
static int32_t patched_level(int32_t x, int32_t y) {
    uint32_t patch = (uint32_t)((x + 64) / 4) * 2246822519u ^ (uint32_t)((y + 64) / 4) * 3266489917u;
    return PLAYER_LEVEL + (int32_t)((patch >> 9) % 90u);
}

void stage_begin(struct stage *s, uint64_t seed) {
    *s = (struct stage){.chance = seed * 2862933555777941757u + 3037000493u, .noise = STAGE_NOISE};
}

void stage_enter(struct stage *s) {
    s->player = true;
    s->x = MOTION_W / 2;
    s->top = 30;
    s->wide = 28;
    s->tall = 80;
}

uint8_t stage_wall(int32_t x, int32_t y) {
    uint32_t block = (uint32_t)(x / 8) * 2654435761u ^ (uint32_t)(y / 8) * 40503u;
    return (uint8_t)(50u + (block >> 7) % 110u + (uint32_t)((x + y) % 2) * 6u);
}

/* Whether the player covers a sample: a head half the body's width over the top fifth, the body under it. */
static bool player_covers(const struct stage *s, int32_t x, int32_t y) {
    int32_t head = s->tall / 5, half = y < s->top + head ? s->wide / 4 : s->wide / 2;
    return s->player && y >= s->top && y < s->top + s->tall && x >= s->x - half && x < s->x + half;
}

static bool thing_covers(const struct stage *s, int32_t x, int32_t y) {
    return s->thing && x >= s->thing_x && x < s->thing_x + STAGE_THING && y >= s->thing_y && y < s->thing_y + STAGE_THING;
}

static int32_t noise(struct stage *s) {
    s->chance = s->chance * 6364136223846793005u + 1442695040888963407u;
    return (int32_t)((s->chance >> 33) % (2u * (uint32_t)s->noise + 1u)) - s->noise;
}

void stage_picture(struct stage *s, uint8_t luma[MOTION_PIXELS]) {
    for (int32_t y = 0; y < MOTION_H; y++) {
        for (int32_t x = 0; x < MOTION_W; x++) {
            int32_t level = stage_wall(x, y);
            level = thing_covers(s, x, y) ? patched_level(x - s->thing_x, y - s->thing_y) : level;
            level = player_covers(s, x, y) ? patched_level(x - s->x, y - s->top) : level;
            level += s->light + noise(s);
            luma[y * MOTION_W + x] = (uint8_t)(level < 0 ? 0 : (level > 255 ? 255 : level));
        }
    }
}
