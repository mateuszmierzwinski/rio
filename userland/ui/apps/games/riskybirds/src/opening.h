/* opening: the pictures before the first flight (and again from the Help
 * menu): three scenes of the story, each the field itself in one of its
 * stages with a flock set into it by hand, moving gently, with two lines of
 * words. No flight is flown in them: the scenes are made from the opening's
 * clock alone, so the same step always gives the same picture. */
#ifndef RIO_GAMES_RISKYBIRDS_OPENING_H
#define RIO_GAMES_RISKYBIRDS_OPENING_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "riskybirds.h"
#include "scene.h"
#include "text.h"

/* The flight and the scene that stand for the opening `clock` steps into
 * it: what painting_field is given. For a clock past the opening's end, the
 * last scene's last moment. */
void opening_stage(uint32_t clock, struct riskybirds *run, struct scene *scene);

/* The opening's picture at `clock` into `field`, with its caption. */
void opening_paint(struct canvas *field, const struct canvas_font *font, uint32_t clock);

/* Whether the opening is over at `clock`. */
bool opening_is_over(uint32_t clock);

#endif
