/* painting: the field of Risky Birds as a picture: the sky of the stage,
 * the sun or the moon, the far shore and the islands, clouds, rain, the
 * water, the swells and the reeds, the wind, the flock, and what flies off
 * them. Drawn with the canvas's shapes alone (brush.h), into any canvas of
 * the field's size: the window's, or one in memory for a test.
 *
 * It reads the flight (riskybirds.h) and what the picture remembers
 * (scene.h) and changes neither. */
#ifndef RIO_GAMES_RISKYBIRDS_PAINTING_H
#define RIO_GAMES_RISKYBIRDS_PAINTING_H

#include <stdint.h>

#include "canvas.h"
#include "palette.h"
#include "plumage.h"
#include "riskybirds.h"
#include "scene.h"
#include "text.h"

#define PAINTING_W (RISKYBIRDS_WIDTH / 256)
#define PAINTING_H (RISKYBIRDS_HEIGHT / 256)
#define PAINTING_WATER (RISKYBIRDS_WATER / 256) /* the row of the water's surface */

/* What every part of the picture is given. */
struct painting {
    struct canvas *c; /* the field, its top left at (0, 0) */
    const struct riskybirds *run;
    const struct scene *scene;
    struct palette palette; /* the stage's, turning out of the one before */
    uint32_t turn;          /* a number for the palette: the same number, the same palette */
};

/* A bird to draw: where its middle is, in the field's pixels, and how it holds itself. */
struct painting_bird {
    float x, y;
    struct plumage_bird plumage;
    uint32_t phase; /* of its wing beat */
    int32_t tilt;   /* plumage_tilt's */
    canvas_color body, shade, wing; /* the body, the wing on the far side, the flight feathers */
};

/* The whole field for a flight and its scene, into `field` (PAINTING_W by
 * PAINTING_H; a smaller canvas takes what fits). */
void painting_field(struct canvas *field, const struct riskybirds *run, const struct scene *scene);

/* The palette a flight is drawn in after `ticks` steps, and its number. */
struct palette painting_palette(uint32_t ticks, uint32_t *turn);

/* One bird, as the flock's are drawn. */
void painting_a_bird(struct canvas *c, const struct painting_bird *bird);

/* The parts, in the order they are laid down (painting_field calls them). */
void backdrop_paint(const struct painting *p);
void world_paint_behind(const struct painting *p);
void world_paint_hazards(const struct painting *p);
void world_paint_front(const struct painting *p);
void flock_paint(const struct painting *p);

#endif
