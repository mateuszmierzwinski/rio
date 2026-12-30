/* backdrop: what stands still behind a stage: the sky's colours from top to
 * water, the stars, the sun and the moon, the mist of the skimming air, the
 * haven's line, the water's own colours. It is made once for a palette into
 * pixels kept here and laid into the field in one copy a frame; only while
 * one stage turns into the next is it made again, every few steps. */
#include "brush.h"
#include "painting.h"
#include "scenery.h"

#define SKY_KNEE 180 /* the row at which the sky's second colour stands */
#define STARS 96u
#define SUN_RADIUS 17
#define MOON_RADIUS 15
#define HAVEN_ROW (RISKYBIRDS_HAVEN / 256)
#define SKIM_ROW (RISKYBIRDS_SKIM / 256)

static uint32_t pixels[PAINTING_W * PAINTING_H];
static struct canvas kept = {pixels, PAINTING_W, PAINTING_H, PAINTING_W};
static uint32_t kept_turn = UINT32_MAX; /* the palette the kept pixels are of */

static canvas_color of(const struct palette *pal, uint32_t which, uint8_t alpha) {
    return brush_colour(pal->colour[which], alpha);
}

/* The sky's colour at a row: from the top's to the low sky's at the knee, then to the glow at the water. */
static struct palette_rgb sky_at(const struct palette *pal, int32_t row) {
    if (row < SKY_KNEE) {
        return palette_mix(pal->colour[PALETTE_SKY_TOP], pal->colour[PALETTE_SKY_LOW], row * 256 / SKY_KNEE);
    }
    return palette_mix(pal->colour[PALETTE_SKY_LOW], pal->colour[PALETTE_GLOW],
                       (row - SKY_KNEE) * 256 / (PAINTING_WATER - SKY_KNEE));
}

static void bake_the_sky(const struct palette *pal) {
    for (int32_t row = 0; row < PAINTING_WATER; row++) {
        brush_fill(&kept, (struct canvas_rect){0, row, PAINTING_W, 1}, brush_colour(sky_at(pal, row), 255));
    }
}

/* The stars, fainter towards the water; the brightest are two pixels across. */
static void bake_the_stars(const struct palette *pal) {
    int32_t strength = pal->amount[PALETTE_STARS];
    for (uint32_t i = 0; i < STARS && strength > 0; i++) {
        int32_t x, y, size;
        uint8_t bright;
        scenery_star(SCENERY_SEED, i, PAINTING_W, PAINTING_WATER - 40, &x, &y, &bright);
        size = bright > 215 ? 2 : 1;
        bright = (uint8_t)(bright * strength / 255 * (PAINTING_WATER - y) / PAINTING_WATER);
        brush_over(&kept, (struct canvas_rect){x, y, size, size}, of(pal, PALETTE_FOAM, bright));
    }
}

/* The sun or the moon with its light around it; nothing for one that is set. */
static void bake_an_orb(const struct palette *pal, uint32_t which, int32_t radius) {
    uint32_t across = which == PALETTE_SUN ? PALETTE_SUN_X : PALETTE_MOON_X;
    int32_t x = pal->amount[across], y = pal->amount[across + 1u];
    if (y - 3 * radius >= PAINTING_WATER) {
        return;
    }
    brush_disc(&kept, x, y, radius * 3, of(pal, which, 18));
    brush_disc(&kept, x, y, radius * 2, of(pal, which, 34));
    brush_disc(&kept, x, y, radius + 3, of(pal, which, 70));
    brush_disc(&kept, x, y, radius, of(pal, which, 255));
}

/* The moon's grey seas, so that it is the moon and not a lamp. */
static void bake_the_moons_seas(const struct palette *pal) {
    int32_t x = pal->amount[PALETTE_MOON_X], y = pal->amount[PALETTE_MOON_Y];
    if (y - MOON_RADIUS < PAINTING_WATER) {
        brush_disc(&kept, x - 4, y - 3, 5, of(pal, PALETTE_SKY_LOW, 46));
        brush_disc(&kept, x + 5, y + 4, 3, of(pal, PALETTE_SKY_LOW, 40));
        brush_disc(&kept, x + 3, y - 7, 2, of(pal, PALETTE_SKY_LOW, 34));
    }
}

/* The air: a faint dashed line under the haven, and the mist that thickens towards the water where a bird skims. */
static void bake_the_air(const struct palette *pal) {
    const int32_t bands = 5, band = (PAINTING_WATER - SKIM_ROW) / bands;
    for (int32_t x = 4; x < PAINTING_W; x += 20) {
        brush_over(&kept, (struct canvas_rect){x, HAVEN_ROW, 9, 1}, of(pal, PALETTE_FOAM, 70));
    }
    for (int32_t i = 0; i < bands; i++) {
        brush_over(&kept, (struct canvas_rect){0, SKIM_ROW + i * band, PAINTING_W, PAINTING_WATER - SKIM_ROW - i * band},
                   of(pal, PALETTE_FOAM, 9));
    }
}

static void bake_the_water(const struct palette *pal) {
    const int32_t deep = PAINTING_H - PAINTING_WATER;
    for (int32_t row = 0; row < deep; row++) {
        struct palette_rgb colour = palette_mix(pal->colour[PALETTE_WATER_TOP], pal->colour[PALETTE_WATER_LOW], row * 256 / deep);
        brush_fill(&kept, (struct canvas_rect){0, PAINTING_WATER + row, PAINTING_W, 1}, brush_colour(colour, 255));
    }
    brush_over(&kept, (struct canvas_rect){0, PAINTING_WATER, PAINTING_W, 1}, of(pal, PALETTE_FOAM, 120));
    brush_over(&kept, (struct canvas_rect){0, PAINTING_WATER + 1, PAINTING_W, 2}, of(pal, PALETTE_GLOW, 50));
}

static void bake(const struct palette *pal) {
    bake_the_sky(pal);
    bake_the_stars(pal);
    bake_an_orb(pal, PALETTE_SUN, SUN_RADIUS);
    bake_an_orb(pal, PALETTE_MOON, MOON_RADIUS);
    bake_the_moons_seas(pal);
    bake_the_air(pal);
    bake_the_water(pal);
}

void backdrop_paint(const struct painting *p) {
    if (p->turn != kept_turn) {
        bake(&p->palette);
        kept_turn = p->turn;
    }
    brush_copy(p->c, 0, 0, &kept, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H});
}
