/* weather: what the sky is like at a height of the climb, for the picture:
 * six stages from the meadow to the night garden, each with its name and
 * its colours, one turning into the next over WEATHER_TURN of height. The
 * last has no end, as the beanstalk has none. Numbers only. */
#ifndef RIO_GAMES_LEAFLEAP_WEATHER_H
#define RIO_GAMES_LEAFLEAP_WEATHER_H

#include <stdint.h>

#define WEATHER_STAGES 6u
#define WEATHER_TURN 500 /* pixels of height a stage's colours take to come in */

enum {
    WEATHER_MEADOW,
    WEATHER_TREETOPS,
    WEATHER_RAIN,
    WEATHER_ABOVE_THE_CLOUDS,
    WEATHER_EVENING,
    WEATHER_NIGHT_GARDEN,
};

struct weather_rgb {
    uint8_t r, g, b;
};

struct weather_palette {
    struct weather_rgb sky_high, sky_low; /* the sky at the view's top and at its foot */
    struct weather_rgb cloud;
    struct weather_rgb stalk, leaf;
    struct weather_rgb mist;
    uint8_t stars; /* how strongly the stars show, 0 to 255 */
    uint8_t rain;  /* and the rain */
    uint8_t sun;   /* and the sun; the moon shows as the stars do */
};

/* The height in pixels a stage begins at; the last stage's for any stage beyond. */
int32_t weather_stage_start(uint32_t stage);

/* The stage at a height in pixels: the meadow at or below the ground. */
uint32_t weather_stage_at(int32_t height);

/* A stage's name; the last stage's for any stage beyond. */
const char *weather_stage_name(uint32_t stage);

/* The colours at a height: the stage's own, turning out of the stage below over its first WEATHER_TURN pixels. */
struct weather_palette weather_palette_at(int32_t height);

/* One colour `part` 256ths of the way from `from` to `to`; `part` beyond 0 to 256 counts as the nearer end. */
struct weather_rgb weather_mix(struct weather_rgb from, struct weather_rgb to, int32_t part);

#endif
