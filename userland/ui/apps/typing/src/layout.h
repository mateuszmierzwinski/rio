/* layout: where things stand in the tutor's window, and how a text is cut
 * into lines. The text to type is set in a font of one width a character,
 * so a line is a count of characters and all of this is arithmetic. Pure. */
#ifndef RIO_TYPING_LAYOUT_H
#define RIO_TYPING_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define LAYOUT_W 1000
#define LAYOUT_H 640
#define LAYOUT_TOP 48          /* under the window's tab and the menu bar */
#define LAYOUT_PAD 24
#define LAYOUT_NONE (-1)

#define LAYOUT_LESSON_COLUMNS 4
#define LAYOUT_TEXT_COLUMNS 50u /* characters a line of the text to type */
#define LAYOUT_TEXT_PITCH 18    /* pixels a character */
#define LAYOUT_TEXT_LINES 3u    /* lines shown at once */
#define LAYOUT_LINES_MAX 96u
#define LAYOUT_FIGURES 3u
#define LAYOUT_BUTTON_W 150
#define LAYOUT_BUTTON_H 40

/* A line of a text: where it starts and how many characters it has. */
struct layout_line {
    uint16_t start, length;
};

/* The first `length` characters of a text cut into lines of at most
 * `columns`: a line ends after a space where the next word would not fit,
 * and the space stays at its end; a word longer than a line is cut. How
 * many lines, at most `room`; what does not fit them is left out. */
uint32_t layout_wrap(const char *text, uint32_t length, uint32_t columns, struct layout_line *line, uint32_t room);

/* The line the character at `at` is in (the last line past the end; 0 with no lines). */
uint32_t layout_line_of(const struct layout_line *line, uint32_t lines, uint32_t at);

/* The first line to show so that line `current` is seen with the line
 * before it, when `shown` lines fit. */
uint32_t layout_first_shown(uint32_t lines, uint32_t current, uint32_t shown);

/* A lesson's card in the list, and the lesson under a point (LAYOUT_NONE: none). */
struct canvas_rect layout_lesson_card(uint32_t index);
int32_t layout_lesson_at(uint32_t lessons, int32_t x, int32_t y);

/* The panel the text to type stands in, and the cell of one character of it. */
struct canvas_rect layout_text_panel(void);
struct canvas_rect layout_text_cell(uint32_t column, uint32_t shown_line);

/* The drawn keyboard, the two hands beside it, and the plates of the live figures. */
struct canvas_rect layout_board(void);
struct canvas_rect layout_hand(bool left);
struct canvas_rect layout_figure(uint32_t index);

/* The card a result or a choice stands on. */
struct canvas_rect layout_card(void);

/* Button `index` of a row of `count`, centred, its top at `y`; and the button under a point. */
struct canvas_rect layout_button(uint32_t index, uint32_t count, int32_t y);
int32_t layout_button_at(uint32_t count, int32_t y, int32_t px, int32_t py);

/* The field a learner's name is written in, the rows of the learners there are, and the row under a point. */
struct canvas_rect layout_name_field(void);
struct canvas_rect layout_learner_row(uint32_t index);
int32_t layout_learner_at(uint32_t learners, int32_t x, int32_t y);

#endif
