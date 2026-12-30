#include "scenery.h"

/* What a layer is: its pace against the flock's, and its cells. */
struct layer_plan {
    int32_t pace, of; /* it moves `pace` pixels for every `of` flown */
    int32_t cell;     /* a cell's width */
};

static const struct layer_plan layers[SCENERY_LAYERS] = {
    [SCENERY_FAR] = {1, 8, 230},
    [SCENERY_CLOUDS] = {1, 5, 210},
    [SCENERY_MID] = {1, 3, 170},
    [SCENERY_FRONT] = {3, 2, 84},
};

/* What a cell of a layer may hold in a stage: `kind` in `often` cells of 8, between two sizes. */
struct cell_plan {
    uint32_t kind, often;
    int32_t width_least, width_most, height_least, height_most;
};

static const struct cell_plan plans[SCENERY_LAYERS][LORE_STAGES] = {
    [SCENERY_FAR] = {{SCENERY_HILL, 7, 190, 300, 18, 44}, {SCENERY_ISLET, 2, 60, 110, 8, 16},
                     {SCENERY_ISLET, 1, 60, 100, 8, 14}, {SCENERY_LIGHTHOUSE, 3, 70, 100, 40, 58},
                     {SCENERY_CLIFF, 7, 200, 300, 30, 62}},
    [SCENERY_CLOUDS] = {{SCENERY_CLOUD, 3, 90, 150, 14, 22}, {SCENERY_CLOUD, 3, 80, 130, 12, 18},
                        {SCENERY_CLOUD, 6, 150, 210, 24, 38}, {SCENERY_CLOUD, 2, 80, 140, 10, 16},
                        {SCENERY_CLOUD, 4, 90, 160, 12, 20}},
    [SCENERY_MID] = {{SCENERY_REEDBED, 6, 70, 130, 12, 24}, {SCENERY_ROCK, 1, 26, 44, 8, 14},
                     {SCENERY_ROCK, 3, 30, 56, 10, 20}, {SCENERY_ROCK, 2, 26, 48, 8, 16},
                     {SCENERY_REEDBED, 5, 70, 130, 12, 22}},
    [SCENERY_FRONT] = {{SCENERY_TUFT, 6, 20, 40, 10, 22}, {SCENERY_NOTHING, 0, 0, 0, 0, 0},
                       {SCENERY_NOTHING, 0, 0, 0, 0, 0}, {SCENERY_NOTHING, 0, 0, 0, 0, 0},
                       {SCENERY_TUFT, 5, 20, 40, 10, 20}},
};

static const struct layer_plan *layer_of(uint32_t layer) {
    return &layers[layer < SCENERY_LAYERS ? layer : SCENERY_LAYERS - 1u];
}

/* SplitMix64's mixing of the three numbers, folded to 32 bits. */
uint32_t scenery_hash(uint32_t seed, uint32_t a, uint32_t b) {
    uint64_t z = ((uint64_t)seed << 32 | a) + (uint64_t)b * 0x9e3779b97f4a7c15u + 0x9e3779b97f4a7c15u;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return (uint32_t)((z ^ (z >> 31)) >> 32);
}

int64_t scenery_parallax(uint32_t layer, int64_t scroll) {
    const struct layer_plan *plan = layer_of(layer);
    return scroll <= 0 ? 0 : scroll / 256 * plan->pace / plan->of;
}

int32_t scenery_cell_width(uint32_t layer) {
    return layer_of(layer)->cell;
}

/* The place in a layer from which a stage's things stand: what was in the field when it began stays the stage before. */
static int64_t stage_edge(int64_t begun, uint32_t layer, int32_t field) {
    if (begun == SCENERY_NOT_YET || begun == SCENERY_ALWAYS) {
        return begun;
    }
    return scenery_parallax(layer, begun) + field;
}

uint32_t scenery_stage_of(const int64_t begun[LORE_STAGES], uint32_t layer, int64_t place, int32_t field) {
    uint32_t stage = 0;
    for (uint32_t next = 1; next < LORE_STAGES; next++) {
        if (place >= stage_edge(begun[next], layer, field)) {
            stage = next;
        }
    }
    return stage;
}

/* A number from `least` to `most` picked by `grain`. */
static int32_t picked(uint32_t grain, int32_t least, int32_t most) {
    return most > least ? least + (int32_t)(grain % (uint32_t)(most - least + 1)) : least;
}

struct scenery_item scenery_item_at(uint32_t seed, uint32_t layer, int64_t cell, uint32_t stage) {
    const struct cell_plan *plan;
    struct scenery_item item = {.kind = SCENERY_NOTHING};
    uint32_t grain, room;
    layer = layer < SCENERY_LAYERS ? layer : SCENERY_LAYERS - 1u;
    plan = &plans[layer][stage < LORE_STAGES ? stage : LORE_STAGES - 1u];
    grain = scenery_hash(seed, layer, (uint32_t)cell ^ (uint32_t)((uint64_t)cell >> 32));
    if ((grain & 7u) >= plan->often) {
        return item;
    }
    item.kind = plan->kind;
    item.grain = scenery_hash(grain, layer, 1u);
    item.width = picked(grain >> 3, plan->width_least, plan->width_most);
    item.height = picked(grain >> 12, plan->height_least, plan->height_most);
    room = (uint32_t)(layers[layer].cell > item.width ? layers[layer].cell - item.width : 0);
    item.at = (int32_t)((grain >> 20) % (room + 1u));
    return item;
}

/* A parabola for each half of the turn: close to a sine, in whole numbers. */
int32_t scenery_wave(uint32_t at) {
    const int32_t half = (int32_t)(SCENERY_WAVE_TURN / 2u);
    int32_t in_turn = (int32_t)(at % SCENERY_WAVE_TURN), in_half = in_turn % half;
    int32_t height = 4 * SCENERY_WAVE_WHOLE * in_half / half * (half - in_half) / half;
    return in_turn < half ? height : -height;
}

void scenery_star(uint32_t seed, uint32_t index, int32_t width, int32_t height, int32_t *x, int32_t *y, uint8_t *bright) {
    uint32_t grain = scenery_hash(seed, 0x57a7u, index);
    *x = width > 0 ? (int32_t)(grain % (uint32_t)width) : 0;
    *y = height > 0 ? (int32_t)((grain >> 12) % (uint32_t)height) : 0;
    *bright = (uint8_t)(40u + (grain >> 24) % 216u);
}
