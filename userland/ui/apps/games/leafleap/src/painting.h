/* painting: a climb of Leafleap as a picture: the sky of its height (the
 * sun, clouds, rain, the moon and the stars), the meadow, the beanstalk
 * and its leaves, Kip, the mist, and the player's own outline in a corner
 * with the signs of what the game reads. Drawn with the canvas's shapes
 * alone, no bitmaps but the outline, into any canvas of the field's size:
 * the window's, or one in memory for a test or a picture on the host.
 *
 * It reads the climb (leafleap.h) and changes nothing. */
#ifndef RIO_GAMES_LEAFLEAP_PAINTING_H
#define RIO_GAMES_LEAFLEAP_PAINTING_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "leafleap.h"
#include "steer.h"
#include "weather.h"

#define PAINTING_W (LEAFLEAP_WIDTH / 256)
#define PAINTING_H (LEAFLEAP_HEIGHT / 256)

/* What every part of the picture is given. */
struct painting {
    struct canvas *c; /* the field, its top left at (0, 0) */
    const struct leafleap *g;
    struct weather_palette palette; /* of the view's height */
};

/* The player's outline and what the game reads of it. */
struct painting_panel {
    const uint8_t *outline;       /* the kit's, MOTION_OUTLINE_BYTES; NULL: no camera, and no panel */
    const struct motion_vector *vectors; /* the kit's, MOTION_CELLS of them as a mirror shows; NULL: none drawn */
    struct steer_reading reading; /* which signs are lit */
    bool steering;                /* the kit knows where the player rests: the frame turns green */
};

/* The whole field for a climb, into `field` (PAINTING_W by PAINTING_H; a smaller canvas takes what fits). */
void painting_field(struct canvas *field, const struct leafleap *g);

/* The player's outline and the signs, over the field's lower left corner. */
void painting_panel(struct canvas *field, const struct painting_panel *panel);

/* Where the panel's plate stands in the field: whole while the kit does not steer, small once it does. */
struct canvas_rect painting_panel_place(bool steering);

/* A palette's colour at an opacity, as the canvas takes it. */
canvas_color painting_colour(struct weather_rgb colour, uint8_t alpha);

/* The field's row of a height of the climb. */
int32_t painting_row(const struct painting *p, int32_t height);

/* An oval around (x, y), `across` and `down` from its middle to its edge. */
void painting_oval(struct canvas *c, int32_t x, int32_t y, int32_t across, int32_t down, canvas_color colour);

/* A number from 0 to `most` and back, evenly, as `clock` goes round `period`: a sway, a twinkle. */
int32_t painting_swing(uint32_t clock, uint32_t period, int32_t most);

/* Where the beanstalk's stem stands at a height in pixels. */
int32_t painting_stem_x(int32_t height_px);

/* The parts, in the order they are laid down (painting_field calls them). */
void sky_paint(const struct painting *p);
void stalk_paint(const struct painting *p);
void kip_paint(const struct painting *p);
void mist_paint(const struct painting *p);

#endif
