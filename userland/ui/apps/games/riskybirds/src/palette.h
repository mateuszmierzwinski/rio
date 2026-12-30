/* palette: the colours and the weather of each stage of the crossing, and
 * the blend from one stage to the next. A palette is a row of colours and a
 * row of amounts (how strong the stars are, how much rain, where the sun
 * and the moon stand), so that blending two is the same sum for every entry
 * and the sun goes down as one stage turns into the next.
 *
 * Pure: numbers only. */
#ifndef RIO_GAMES_RISKYBIRDS_PALETTE_H
#define RIO_GAMES_RISKYBIRDS_PALETTE_H

#include <stdint.h>

enum palette_colour {
    PALETTE_SKY_TOP = 0, /* the sky at the top of the field */
    PALETTE_SKY_LOW,     /* two thirds of the way down */
    PALETTE_GLOW,        /* the sky where it meets the water */
    PALETTE_WATER_TOP,
    PALETTE_WATER_LOW,
    PALETTE_FAR,         /* the far scenery */
    PALETTE_NEAR,        /* the nearer scenery */
    PALETTE_CLOUD,
    PALETTE_SWELL_LIT,   /* a swell's side towards the light */
    PALETTE_SWELL_SHADE,
    PALETTE_FOAM,        /* crests, spray, glints */
    PALETTE_REED,
    PALETTE_BODY,        /* a bird's body */
    PALETTE_WING,        /* a bird's flight feathers */
    PALETTE_SUN,
    PALETTE_MOON,
    PALETTE_INK,         /* the stage's line of words */
    PALETTE_COLOURS,
};

enum palette_amount {
    PALETTE_STARS = 0, /* each of these four from 0 (none) to 255 */
    PALETTE_CLOUDS,
    PALETTE_RAIN,
    PALETTE_FIREFLIES,
    PALETTE_SUN_X,     /* where the sun and the moon stand in the field, in pixels: below the water is set */
    PALETTE_SUN_Y,
    PALETTE_MOON_X,
    PALETTE_MOON_Y,
    PALETTE_AMOUNTS,
};

struct palette_rgb {
    uint8_t r, g, b;
};

struct palette {
    struct palette_rgb colour[PALETTE_COLOURS];
    int16_t amount[PALETTE_AMOUNTS];
};

/* A number `share` / 256 of the way from `from` to `to`; a share below 0 is 0 and one above 256 is 256. */
int32_t palette_between(int32_t from, int32_t to, int32_t share);

struct palette_rgb palette_mix(struct palette_rgb from, struct palette_rgb to, int32_t share);

/* A stage's own palette; the last stage's for anything past it. */
const struct palette *palette_of_stage(uint32_t stage);

/* Every colour and amount `share` / 256 of the way from one palette to another. */
struct palette palette_blend(const struct palette *from, const struct palette *to, int32_t share);

/* The palette of a stage that is `share` / 256 itself and the stage before
 * for the rest. The first stage has none before it and is always itself. */
struct palette palette_turning(uint32_t stage, int32_t share);

#endif
