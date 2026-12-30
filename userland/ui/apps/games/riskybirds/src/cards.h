/* cards: the words laid over the field: a stage's quiet line as it begins,
 * the plate that says how to start or that the flight is paused, the card at
 * a flight's end that tells how far the flock got in the story's terms, and
 * the caption of an opening scene. The plates are the desktop's own (the
 * look's field and ink), so they follow day and night; the lines without a
 * plate are in the stage's ink. */
#ifndef RIO_GAMES_RISKYBIRDS_CARDS_H
#define RIO_GAMES_RISKYBIRDS_CARDS_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "riskybirds.h"
#include "scene.h"
#include "text.h"

#define CARDS_END_AFTER 34u /* steps after the leader is lost before the card comes: the fall is seen first */

/* What the end's card is told. */
struct cards_end {
    const struct riskybirds *run;
    const struct scene *scene;
    uint32_t best;   /* the best score of the flights before this one */
};

/* The stage's name and sentence, as strongly as lore_line_alpha says for the flight's step. */
void cards_stage_line(struct canvas *field, const struct canvas_font *font, uint32_t ticks);

/* The game's name over the sky, before the first step of a flight. */
void cards_title(struct canvas *field, const struct canvas_font *font);

/* A plate with one line of words across the middle of the field, under where a flight begins. */
void cards_plate(struct canvas *field, const struct canvas_font *font, const char *words);

/* The card of a flight that is over; nothing until CARDS_END_AFTER steps after its end. */
void cards_flight_end(struct canvas *field, const struct canvas_font *font, const struct cards_end *end);

/* An opening scene's two lines at a strength of 0 to 255, the field dimmed
 * by what is missing to 255, and how to leave in a corner. */
void cards_caption(struct canvas *field, const struct canvas_font *font, uint32_t scene, uint8_t alpha);

/* Whether a score beats the best before it. */
bool cards_is_a_new_best(uint32_t score, uint32_t best);

#endif
