/* frames: flights set up by hand for the pictures' tests and for
 * render_frames: a busy moment of each stage, the fullest field the rules
 * allow, a loss, a flight's end. Host only. */
#ifndef RIO_GAMES_RISKYBIRDS_TEST_FRAMES_H
#define RIO_GAMES_RISKYBIRDS_TEST_FRAMES_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "riskybirds.h"
#include "scene.h"
#include "text.h"

/* The desktop's font from the repository's own copy; false when it is not there. */
bool frames_font(struct canvas_font *font);

/* A canvas of the field's size with `guard` rows of a known colour above
 * and below it, from malloc; `field` is the part between. NULL without memory. */
uint32_t *frames_canvas(struct canvas *field, int32_t guard, uint32_t guard_colour);

/* Whether the `guard` rows above and below a field made by frames_canvas still hold their colour. */
bool frames_guard_is_whole(const uint32_t *pixels, int32_t guard, uint32_t guard_colour);

/* A busy moment `into` steps into a stage: swells, a reed, wind, a stray, a flock of six. */
void frames_busy(uint32_t stage, uint32_t into, struct riskybirds *run, struct scene *scene);

/* The fullest field: every place for a thing taken, a full flock, a full pool of motes, every bird that can fall falling. */
void frames_fullest(uint32_t stage, struct riskybirds *run, struct scene *scene);

/* A flight just ended in a stage, `settled` steps ago. */
void frames_ended(uint32_t stage, uint32_t settled, struct riskybirds *run, struct scene *scene);

#endif
