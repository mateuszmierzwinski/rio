/* art: the tutor's pictures, all drawn in code with the canvas: the
 * keyboard with its keys in their fingers' colours, the two hands, a star,
 * a button, words set in the middle of a box. */
#ifndef RIO_TYPING_ART_H
#define RIO_TYPING_ART_H

#include <stdbool.h>
#include <stdint.h>

#include "aid.h"
#include "canvas.h"
#include "fingers.h"
#include "text.h"

struct art_fonts {
    const struct canvas_font *ui;   /* the desktop's font: every word */
    const struct canvas_font *mono; /* one width a character: the text to type */
};

/* A finger's colour at an opacity. */
canvas_color art_finger(enum finger finger, uint8_t alpha);

canvas_color art_accent(uint8_t alpha); /* what is marked or current */
canvas_color art_good(void);            /* typed right */
canvas_color art_bad(uint8_t alpha);    /* typed wrong */
canvas_color art_gold(void);            /* a star earned */

/* Words with their middle at the middle of `box`, their baseline `down` pixels under its top. */
void art_words(struct canvas *c, const struct canvas_font *font, struct canvas_rect box, int32_t down, float px,
               const char *words, canvas_color colour);

/* A star of five points around (cx, cy). */
void art_star(struct canvas *c, int32_t cx, int32_t cy, int32_t radius, canvas_color colour);

/* A button: a plate with its word inside a thin line, the accent's when marked. */
void art_button(struct canvas *c, const struct canvas_font *font, struct canvas_rect at, const char *label, bool marked);

/* The keyboard in `at`: every key tinted in its finger's colour, the
 * aid's keys in the full colour, and inside a line of the wrong colour
 * when `warn` (a wrong key was just struck). */
void art_board(struct canvas *c, const struct art_fonts *fonts, struct canvas_rect at, const struct aid *aid, bool warn);

/* One hand in `at`, palm down, its fingers in their colours and the aid's fingers in the full colour. */
void art_hand(struct canvas *c, struct canvas_rect at, bool left, const struct aid *aid);

#endif
