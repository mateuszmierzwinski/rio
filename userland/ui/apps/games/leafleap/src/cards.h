/* cards: the words laid over the field: the game's name on the meadow, the
 * leaf the climb has reached, a plate that says what the camera needs or
 * that the game is paused, and the card at a climb's end. The plates are
 * the desktop's own (the look's field and ink), so they follow day and
 * night. */
#ifndef RIO_GAMES_LEAFLEAP_CARDS_H
#define RIO_GAMES_LEAFLEAP_CARDS_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "leafleap.h"
#include "text.h"

#define CARDS_END_AFTER 20u /* steps after a climb's end before its card comes: Kip is seen floating first */
#define CARDS_TOP 14        /* the row of a plate at the field's top */
#define CARDS_MIDDLE 250    /* and of one in its middle */

/* The game's name and a line under it, over the sky: before Kip has left the meadow. */
void cards_title(struct canvas *field, const struct canvas_font *font);

/* "Leaf 12" at the field's top left; nothing on the meadow. */
void cards_height(struct canvas *field, const struct canvas_font *font, uint32_t reached);

/* A plate with one line of words, its top at row `y`; the words are made smaller when they would not fit. Nothing for no words. */
void cards_plate(struct canvas *field, const struct canvas_font *font, int32_t y, const char *words);

/* The card of a climb that is over: the leaf reached, the best before it or that this is a new best, and how to climb again. Nothing until CARDS_END_AFTER steps after the end. */
void cards_end(struct canvas *field, const struct canvas_font *font, const struct leafleap *g, uint32_t best);

/* Whether a climb's height beats the best before it. */
bool cards_is_a_new_best(uint32_t reached, uint32_t best);

#endif
