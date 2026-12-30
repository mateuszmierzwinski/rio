/* scenery: what stands along the crossing, made from a seed: the far
 * shore's hills, islets, a lighthouse, rocks, reed beds, clouds, stars. The
 * world is cut into cells along each layer; a cell and the seed give its
 * one thing, always the same, so the Wide Water is one place and a test can
 * pin it. Layers move slower the farther they are (parallax), and a thing
 * belongs to the stage that had begun when its place came into the field.
 *
 * Pure: whole numbers only, no drawing. */
#ifndef RIO_GAMES_RISKYBIRDS_SCENERY_H
#define RIO_GAMES_RISKYBIRDS_SCENERY_H

#include <stdbool.h>
#include <stdint.h>

#include "lore.h"

#define SCENERY_SEED 0x52494f31u /* the one sea every flight crosses */
#define SCENERY_NOT_YET INT64_MAX /* a stage that has not begun */
#define SCENERY_ALWAYS INT64_MIN  /* a stage that had begun before the flight did */
#define SCENERY_WAVE_WHOLE 256    /* the height of scenery_wave's crest */
#define SCENERY_WAVE_TURN 1024u   /* the steps of one whole wave */

enum scenery_layer {
    SCENERY_FAR = 0, /* the far shore and the islands: one pixel for eight flown */
    SCENERY_CLOUDS,  /* one for five */
    SCENERY_MID,     /* rocks and reed beds at the horizon: one for three */
    SCENERY_FRONT,   /* tufts along the near edge: three for two */
    SCENERY_LAYERS,
};

enum scenery_kind {
    SCENERY_NOTHING = 0,
    SCENERY_HILL,       /* a long low rise of land */
    SCENERY_ISLET,      /* a small one alone in the water */
    SCENERY_LIGHTHOUSE, /* on its rock, its lamp turning */
    SCENERY_CLIFF,      /* the Morning Shore's steep land, trees on it */
    SCENERY_ROCK,
    SCENERY_REEDBED,
    SCENERY_CLOUD,
    SCENERY_TUFT,
};

/* One thing in a cell of a layer. */
struct scenery_item {
    uint32_t kind;
    int32_t at;     /* its left edge from the cell's left edge, in pixels */
    int32_t width, height;
    uint32_t grain; /* chance of its own, for the small differences between two of a kind */
};

/* A number that the three given always give, spread over all 32 bits. */
uint32_t scenery_hash(uint32_t seed, uint32_t a, uint32_t b);

/* How far a layer has moved when `scroll` (in 1/256 pixel) has been flown:
 * whole pixels, 0 for a flight that has not moved or a scroll below 0. */
int64_t scenery_parallax(uint32_t layer, int64_t scroll);

/* A layer's cell width in pixels. */
int32_t scenery_cell_width(uint32_t layer);

/* The stage a place of a layer belongs to. `begun[k]` is the scroll (1/256
 * pixel) at which stage k began, SCENERY_NOT_YET or SCENERY_ALWAYS; `place`
 * is in the layer's own pixels; `field` is the field's width: a stage's
 * things come in at the right edge from the moment it begins. */
uint32_t scenery_stage_of(const int64_t begun[LORE_STAGES], uint32_t layer, int64_t place, int32_t field);

/* The thing in a cell of a layer in a stage: SCENERY_NOTHING for most
 * cells of the emptier stages. The same for the same arguments, always. */
struct scenery_item scenery_item_at(uint32_t seed, uint32_t layer, int64_t cell, uint32_t stage);

/* A smooth wave for swaying and bobbing things: from -SCENERY_WAVE_WHOLE to
 * +SCENERY_WAVE_WHOLE and back over SCENERY_WAVE_TURN steps of `at`, 0 at 0. */
int32_t scenery_wave(uint32_t at);

/* Star `index` of a sky `width` by `height`: where it stands, and how bright it is (40 to 255). */
void scenery_star(uint32_t seed, uint32_t index, int32_t width, int32_t height, int32_t *x, int32_t *y, uint8_t *bright);

#endif
