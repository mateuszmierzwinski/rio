/* world_behind: what lies behind the flock and moves: stars that twinkle,
 * the far shore and its islands, clouds, light inside the storm, rocks and
 * reed beds at the horizon, and the water's own life (glints, the sun's or
 * the moon's road on it). Each layer moves at its own pace (scenery.h). */
#include "brush.h"
#include "painting.h"
#include "scenery.h"

#define TWINKLERS 10u
#define GLINTS 14u
#define ROAD_STEPS 8
#define FLASH_EVERY 190u /* steps between two lights in the storm */
#define FLASH_STEPS 5u

static canvas_color of(const struct painting *p, uint32_t which, uint8_t alpha) {
    return brush_colour(p->palette.colour[which], alpha);
}

/* ── the sky ───────────────────────────────────────────────────────────── */

/* A few of the stars brighten and dim, each in its own time. */
static void paint_the_twinkling(const struct painting *p) {
    int32_t strength = p->palette.amount[PALETTE_STARS];
    for (uint32_t i = 0; i < TWINKLERS && strength > 0; i++) {
        int32_t x, y, pulse = scenery_wave(p->scene->clock * 18u + i * 331u);
        uint8_t bright;
        scenery_star(SCENERY_SEED, i, PAINTING_W, PAINTING_WATER - 40, &x, &y, &bright);
        if (pulse > 0) {
            uint8_t alpha = (uint8_t)(pulse * strength / SCENERY_WAVE_WHOLE * 200 / 255);
            brush_over(p->c, (struct canvas_rect){x - 1, y, 3, 1}, of(p, PALETTE_FOAM, alpha));
            brush_over(p->c, (struct canvas_rect){x, y - 1, 1, 3}, of(p, PALETTE_FOAM, alpha));
        }
    }
}

/* A light far inside the clouds, now and then, while it rains. */
static void paint_the_storms_light(const struct painting *p) {
    uint32_t clock = p->scene->clock, strike = clock / FLASH_EVERY, into = clock % FLASH_EVERY;
    uint32_t grain = scenery_hash(SCENERY_SEED, 0xf1a5u, strike);
    int32_t x = 60 + (int32_t)(grain % 520u), y = 30 + (int32_t)((grain >> 12) % 60u);
    if (p->palette.amount[PALETTE_RAIN] < 128 || into >= FLASH_STEPS) {
        return;
    }
    brush_round(p->c, (struct canvas_rect){x - 90, y - 26, 180, 52}, 26, of(p, PALETTE_FOAM, (uint8_t)(50u - into * 9u)));
    brush_round(p->c, (struct canvas_rect){x - 40, y - 12, 80, 24}, 12, of(p, PALETTE_FOAM, (uint8_t)(70u - into * 12u)));
}

/* ── the things of the layers ──────────────────────────────────────────── */

/* A rise of land on the horizon, `left` its left edge in the field; its top's place is the item's own. */
static struct brush_peak peak_of(const struct scenery_item *item, int32_t left) {
    int32_t apex = left + item->width / 4 + (int32_t)(item->grain % (uint32_t)(item->width / 2 + 1));
    return (struct brush_peak){left, left + item->width, PAINTING_WATER, apex, PAINTING_WATER - item->height};
}

static void paint_a_hill(const struct painting *p, const struct scenery_item *item, int32_t left) {
    struct brush_peak hill = peak_of(item, left);
    brush_peak(p->c, &hill, of(p, PALETTE_FAR, 255), of(p, PALETTE_FAR, 255));
}

/* The Morning Shore: steep land with trees on its back. */
static void paint_a_cliff(const struct painting *p, const struct scenery_item *item, int32_t left) {
    struct brush_peak cliff = peak_of(item, left);
    brush_peak(p->c, &cliff, of(p, PALETTE_FAR, 255), of(p, PALETTE_FAR, 255));
    for (int32_t tree = 0; tree < 3; tree++) {
        int32_t rows = 6 + tree * 5 + (int32_t)(item->grain >> (8 + tree) & 3u);
        int32_t x = brush_slope_at(cliff.apex, cliff.left, rows, item->height) + 4 + tree;
        const float pine[6] = {(float)x - 3.0f, (float)(cliff.top + rows + 1), (float)x + 3.0f, (float)(cliff.top + rows + 1),
                               (float)x, (float)(cliff.top + rows - 9)};
        brush_triangle(p->c, pine, of(p, PALETTE_NEAR, 255));
    }
}

/* A lighthouse on its rock: the tower, the lamp, and the lamp's light coming round. */
static void paint_a_lighthouse(const struct painting *p, const struct scenery_item *item, int32_t left) {
    struct scenery_item rock = {.width = item->width, .height = 9, .grain = item->grain};
    struct brush_peak skerry = peak_of(&rock, left);
    int32_t x = skerry.apex, top = PAINTING_WATER - item->height;
    int32_t turn = scenery_wave(p->scene->clock * 9u + item->grain);
    float reach = (float)turn * 52.0f / (float)SCENERY_WAVE_WHOLE;
    const float beam[6] = {(float)x, (float)top + 2.0f, (float)x + reach, (float)top - 3.0f, (float)x + reach, (float)top + 7.0f};
    brush_peak(p->c, &skerry, of(p, PALETTE_FAR, 255), of(p, PALETTE_FAR, 255));
    brush_over(p->c, (struct canvas_rect){x - 2, top + 4, 4, item->height - 8}, of(p, PALETTE_FAR, 255));
    brush_over(p->c, (struct canvas_rect){x - 3, top, 6, 4}, of(p, PALETTE_NEAR, 255));
    brush_triangle(p->c, beam, of(p, PALETTE_MOON, 54));
    brush_disc(p->c, x, top + 2, 5, of(p, PALETTE_SUN, (uint8_t)(60 + (turn < 0 ? -turn : turn) / 4)));
    brush_over(p->c, (struct canvas_rect){x - 1, top + 1, 2, 2}, of(p, PALETTE_SUN, 255));
}

/* A rock in the water, its side towards the light a little paler. */
static void paint_a_rock(const struct painting *p, const struct scenery_item *item, int32_t left) {
    struct brush_peak rock = peak_of(item, left);
    canvas_color pale = brush_colour(palette_mix(p->palette.colour[PALETTE_NEAR], p->palette.colour[PALETTE_FAR], 150), 255);
    brush_peak(p->c, &rock, of(p, PALETTE_NEAR, 255), pale);
}

/* A bed of reeds at the horizon: a low bank and its stalks, some with heads. */
static void paint_a_reedbed(const struct painting *p, const struct scenery_item *item, int32_t left) {
    struct scenery_item low = {.width = item->width, .height = 5, .grain = item->grain};
    struct brush_peak bank = peak_of(&low, left);
    brush_peak(p->c, &bank, of(p, PALETTE_NEAR, 255), of(p, PALETTE_NEAR, 255));
    for (int32_t stalk = 0; stalk < 7; stalk++) {
        uint32_t grain = scenery_hash(item->grain, 0x5eedu, (uint32_t)stalk);
        int32_t x = left + 8 + stalk * (item->width - 16) / 7 + (int32_t)(grain % 5u);
        int32_t tall = item->height / 2 + (int32_t)((grain >> 8) % (uint32_t)(item->height / 2 + 1));
        brush_over(p->c, (struct canvas_rect){x, PAINTING_WATER - tall, 1, tall}, of(p, PALETTE_NEAR, 255));
        if ((grain >> 20 & 1u) != 0) {
            brush_over(p->c, (struct canvas_rect){x - 1, PAINTING_WATER - tall - 1, 3, 5}, of(p, PALETTE_NEAR, 255));
        }
    }
}

/* A cloud: a long body and two heaps on it, heavier the more cloud the stage has. */
static void paint_a_cloud(const struct painting *p, const struct scenery_item *item, int32_t left) {
    int32_t heavy = p->palette.amount[PALETTE_CLOUDS], w = item->width, h = item->height;
    int32_t y = 22 + (int32_t)(item->grain % 70u) + heavy / 12;
    canvas_color colour = of(p, PALETTE_CLOUD, (uint8_t)(70 + heavy * 120 / 255));
    brush_round(p->c, (struct canvas_rect){left, y, w, h * 2 / 3}, h / 3, colour);
    brush_round(p->c, (struct canvas_rect){left + w / 6, y - h / 3, w * 2 / 5, h * 2 / 3}, h / 3, colour);
    brush_round(p->c, (struct canvas_rect){left + w / 2, y - h / 5, w / 3, h / 2}, h / 4, colour);
}

static void paint_an_item(const struct painting *p, const struct scenery_item *item, int32_t left) {
    switch (item->kind) {
    case SCENERY_HILL:
    case SCENERY_ISLET:
        paint_a_hill(p, item, left);
        break;
    case SCENERY_CLIFF:
        paint_a_cliff(p, item, left);
        break;
    case SCENERY_LIGHTHOUSE:
        paint_a_lighthouse(p, item, left);
        break;
    case SCENERY_ROCK:
        paint_a_rock(p, item, left);
        break;
    case SCENERY_REEDBED:
        paint_a_reedbed(p, item, left);
        break;
    case SCENERY_CLOUD:
        paint_a_cloud(p, item, left);
        break;
    default:
        break;
    }
}

/* Every thing of a layer that reaches into the field: two cells before it too, since a thing may be wider than its cell. */
static void paint_a_layer(const struct painting *p, uint32_t layer) {
    int32_t width = scenery_cell_width(layer);
    int64_t place = scenery_parallax(layer, p->scene->scroll);
    for (int64_t cell = place / width - 2; cell * width < place + PAINTING_W; cell++) {
        uint32_t stage = scenery_stage_of(p->scene->begun, layer, cell * width, PAINTING_W);
        struct scenery_item item = scenery_item_at(SCENERY_SEED, layer, cell, stage);
        paint_an_item(p, &item, (int32_t)(cell * width - place) + item.at);
    }
}

/* ── the water ─────────────────────────────────────────────────────────── */

/* Short lights on the water, the nearer ones passing faster. */
static void paint_the_glints(const struct painting *p) {
    const int32_t deep = PAINTING_H - PAINTING_WATER - 4, lap = PAINTING_W + 60;
    for (uint32_t i = 0; i < GLINTS; i++) {
        uint32_t grain = scenery_hash(SCENERY_SEED, 0x911du, i);
        int32_t row = (int32_t)(grain % (uint32_t)deep), wide = 6 + (int32_t)((grain >> 8) % 16u) + row / 2;
        int64_t passed = p->scene->scroll / 256 * (12 + row) / 40 + p->scene->clock * (uint32_t)(1 + row / 10) / 4u;
        int32_t x = lap - 30 - (int32_t)((passed + (grain >> 12)) % lap);
        int32_t pulse = scenery_wave(p->scene->clock * 22u + grain);
        uint8_t alpha = (uint8_t)(50 + (pulse < 0 ? -pulse : pulse) * 90 / SCENERY_WAVE_WHOLE);
        brush_over(p->c, (struct canvas_rect){x, PAINTING_WATER + 3 + row, wide, 1}, of(p, PALETTE_FOAM, alpha));
    }
}

/* The road the sun or the moon lays on the water under itself: broken lights that shift from side to side. */
static void paint_a_road(const struct painting *p, uint32_t which) {
    uint32_t across = which == PALETTE_SUN ? PALETTE_SUN_X : PALETTE_MOON_X;
    int32_t x = p->palette.amount[across], y = p->palette.amount[across + 1u];
    if (y >= PAINTING_WATER + 8) {
        return;
    }
    for (int32_t step = 0; step < ROAD_STEPS; step++) {
        int32_t shift = scenery_wave(p->scene->clock * 26u + (uint32_t)step * 291u) * (2 + step) / SCENERY_WAVE_WHOLE;
        int32_t wide = 34 - step * 2 + (step & 1) * 8;
        brush_over(p->c, (struct canvas_rect){x - wide / 2 + shift, PAINTING_WATER + 2 + step * 3 + step / 2, wide, 2},
                   of(p, which, (uint8_t)(150 - step * 12)));
    }
}

void world_paint_behind(const struct painting *p) {
    paint_the_twinkling(p);
    paint_a_layer(p, SCENERY_FAR);
    paint_the_storms_light(p);
    paint_a_layer(p, SCENERY_CLOUDS);
    paint_a_layer(p, SCENERY_MID);
    paint_the_glints(p);
    paint_a_road(p, PALETTE_SUN);
    paint_a_road(p, PALETTE_MOON);
}
