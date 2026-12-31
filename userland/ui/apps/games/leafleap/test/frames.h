/* frames: what the pictures' tests and render_frames share: the desktop's
 * font from the repository's own copy, a canvas of the field's size with
 * guard rows, a climb brought to a leaf, and the outline of a player made
 * in code (the motion kit's stage: never a camera's picture). Host only. */
#ifndef RIO_GAMES_LEAFLEAP_TEST_FRAMES_H
#define RIO_GAMES_LEAFLEAP_TEST_FRAMES_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "leafleap.h"
#include "motion.h"
#include "text.h"

/* The desktop's font; false when it is not there. */
bool frames_font(struct canvas_font *font);

/* A canvas of the field's size with `guard` rows of a known colour above
 * and below it, from malloc; `field` is the part between. NULL without memory. */
uint32_t *frames_canvas(struct canvas *field, int32_t guard, uint32_t guard_colour);

/* Whether the `guard` rows above and below a field made by frames_canvas still hold their colour. */
bool frames_guard_is_whole(const uint32_t *pixels, int32_t guard, uint32_t guard_colour);

/* A climb of `seed` played by the pilot until Kip stands on leaf `leaf` or
 * higher, and the view put around Kip there; a fall on the way is undone
 * (Kip is put back on the highest leaf reached), so that every height can
 * be pictured. */
void frames_climb_to(struct leafleap *g, uint64_t seed, uint32_t leaf);

/* Kip put standing on a leaf that is there (a dry one that dropped is whole again), the view around it. */
void frames_stand_on(struct leafleap *g, uint32_t leaf);

/* The kit after it has watched an empty room and a player made in code has
 * walked in, stood, and (with `leaning`) leaned to their left: its outline
 * and moves are what a game would be given. */
void frames_player(struct motion *kit, bool leaning);

#endif
