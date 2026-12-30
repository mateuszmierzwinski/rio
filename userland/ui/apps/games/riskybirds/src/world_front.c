/* world_front: what lies in front of the flock: what flies off it (spray,
 * feathers, sparks), the rain, the reeds along the near edge of the water
 * (below the surface's row, so that none is taken for a reed that can be
 * hit), and the fireflies among them. */
#include "brush.h"
#include "motes.h"
#include "painting.h"
#include "scenery.h"

#define DROPS_MOST 24
#define STROKES 3 /* a drop's */
#define FIREFLIES_MOST 10
#define BLADES 4

static const struct palette_rgb firefly = {226, 255, 150};

static canvas_color of(const struct painting *p, uint32_t which, uint8_t alpha) {
    return brush_colour(p->palette.colour[which], alpha);
}

/* One mote: spray a drop of foam, a feather a pale fleck, a spark a point of the sun's colour. */
static void paint_a_mote(const struct painting *p, const struct mote *m) {
    int32_t x = m->x / 256, y = m->y / 256;
    uint8_t alpha = motes_fade(m);
    switch (m->kind) {
    case MOTES_SPRAY:
        brush_over(p->c, (struct canvas_rect){x, y, 2, 2}, of(p, PALETTE_FOAM, alpha));
        break;
    case MOTES_FEATHER:
        brush_over(p->c, (struct canvas_rect){x, y, 4, 1}, of(p, PALETTE_BODY, alpha));
        break;
    case MOTES_SPARK:
        brush_over(p->c, (struct canvas_rect){x, y, 2, 2}, of(p, PALETTE_SUN, alpha));
        break;
    default:
        break;
    }
}

static void paint_the_motes(const struct painting *p) {
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        paint_a_mote(p, &p->scene->motes.mote[i]);
    }
}

/* The rain: slanted drops, each a few short strokes one beside and under the other, as many as the stage has rain, falling through the field again and again. */
static void paint_the_rain(const struct painting *p) {
    int32_t drops = p->palette.amount[PALETTE_RAIN] * DROPS_MOST / 255;
    for (int32_t i = 0; i < drops; i++) {
        uint32_t grain = scenery_hash(SCENERY_SEED, 0xd409u, (uint32_t)i);
        uint32_t fallen = p->scene->clock * (9u + (grain >> 28)) + (grain >> 8);
        int32_t y = (int32_t)(fallen % (uint32_t)PAINTING_WATER);
        int32_t x = (int32_t)((grain + (uint32_t)PAINTING_W * 8u - fallen / 3u) % (uint32_t)PAINTING_W);
        for (int32_t stroke = 0; stroke < STROKES; stroke++) {
            brush_over(p->c, (struct canvas_rect){x - stroke, y + stroke * 4, 1, 4}, of(p, PALETTE_FOAM, 84));
        }
    }
}

/* A tuft of reeds at the near edge: blades from the bottom of the field, each thinner towards a tip that sways. */
static void paint_a_tuft(const struct painting *p, const struct scenery_item *item, int32_t left) {
    int32_t sway = scenery_wave(p->scene->clock * 11u + item->grain) * 2 / SCENERY_WAVE_WHOLE;
    for (int32_t blade = 0; blade < BLADES; blade++) {
        uint32_t grain = scenery_hash(item->grain, 0xb1adu, (uint32_t)blade);
        int32_t foot = left + blade * item->width / BLADES, tall = item->height - (int32_t)(grain % 7u);
        int32_t lean = (int32_t)(grain >> 8 & 3u) - 1 + sway;
        brush_over(p->c, (struct canvas_rect){foot, PAINTING_H - tall * 2 / 5, 3, tall * 2 / 5}, of(p, PALETTE_REED, 255));
        brush_over(p->c, (struct canvas_rect){foot + (lean > 0 ? 1 : 0), PAINTING_H - tall * 4 / 5, 2, tall * 2 / 5 + 1}, of(p, PALETTE_REED, 255));
        brush_over(p->c, (struct canvas_rect){foot + lean, PAINTING_H - tall, 1, tall / 5 + 1}, of(p, PALETTE_REED, 255));
    }
}

static void paint_the_tufts(const struct painting *p) {
    int32_t width = scenery_cell_width(SCENERY_FRONT);
    int64_t place = scenery_parallax(SCENERY_FRONT, p->scene->scroll);
    for (int64_t cell = place / width - 1; cell * width < place + PAINTING_W; cell++) {
        uint32_t stage = scenery_stage_of(p->scene->begun, SCENERY_FRONT, cell * width, PAINTING_W);
        struct scenery_item item = scenery_item_at(SCENERY_SEED, SCENERY_FRONT, cell, stage);
        if (item.kind == SCENERY_TUFT) {
            paint_a_tuft(p, &item, (int32_t)(cell * width - place) + item.at);
        }
    }
}

/* Fireflies low over the water: each wanders a little and glows in its own time. */
static void paint_the_fireflies(const struct painting *p) {
    int32_t count = p->palette.amount[PALETTE_FIREFLIES] * FIREFLIES_MOST / 255;
    for (int32_t i = 0; i < count; i++) {
        uint32_t grain = scenery_hash(SCENERY_SEED, 0xf1f1u, (uint32_t)i), clock = p->scene->clock;
        int64_t passed = p->scene->scroll / 256 + (grain >> 6);
        int32_t x = PAINTING_W - (int32_t)(passed % PAINTING_W) + scenery_wave(clock * 7u + grain) * 9 / SCENERY_WAVE_WHOLE;
        int32_t y = 218 + (int32_t)((grain >> 20) % 70u) + scenery_wave(clock * 9u + (grain >> 3)) * 6 / SCENERY_WAVE_WHOLE;
        int32_t glow = scenery_wave(clock * 16u + (grain >> 9));
        if (glow > 0) {
            brush_disc(p->c, x, y, 4, brush_colour(firefly, (uint8_t)(glow * 36 / SCENERY_WAVE_WHOLE)));
            brush_over(p->c, (struct canvas_rect){x - 1, y - 1, 2, 2}, brush_colour(firefly, (uint8_t)(glow * 255 / SCENERY_WAVE_WHOLE)));
        }
    }
}

void world_paint_front(const struct painting *p) {
    paint_the_motes(p);
    paint_the_rain(p);
    paint_the_tufts(p);
    paint_the_fireflies(p);
}
