/* sheet — the question asked over the window before unsaved changes would
 * be lost: a card in the window's middle with three answers. Where its
 * parts stand and which answer a press or a key gives; its picture is the
 * window's (paint.h). Pure. */
#ifndef RIO_EDIT_SHEET_H
#define RIO_EDIT_SHEET_H

#include <stdint.h>

#include "canvas.h"

#define SHEET_W 420
#define SHEET_H 150
#define SHEET_BUTTON_W 112
#define SHEET_BUTTON_H 30

/* The answers, in the order their buttons stand from the left. */
enum sheet_answer { SHEET_NO_ANSWER, SHEET_SAVE, SHEET_DISCARD, SHEET_CANCEL, SHEET_ANSWERS };

/* The card, in the middle of what lies under row `top` of a window `width` by `height`. */
struct canvas_rect sheet_card(int32_t width, int32_t height, int32_t top);

/* An answer's button on the card (of no size for SHEET_NO_ANSWER). */
struct canvas_rect sheet_button(struct canvas_rect card, enum sheet_answer answer);

/* The answer whose button holds the point, or SHEET_NO_ANSWER. */
enum sheet_answer sheet_answer_at(struct canvas_rect card, int32_t x, int32_t y);

/* The answer a key gives: Return saves, Escape cancels, D or N discards. */
enum sheet_answer sheet_answer_of_key(uint32_t keysym);

/* A button's words. */
const char *sheet_label(enum sheet_answer answer);

/* The box a line number is typed in, on the card "Go to line" shows (the same card, with a box and no buttons). */
struct canvas_rect sheet_field(struct canvas_rect card);

#endif
