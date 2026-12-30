/* layout: where things stand in the window, with no window. Pure.
 *
 *   +---------------- menu bar ---------------------------------------+
 *   | the field (the turtle draws here)  | the tutor: title and stars |
 *   |                                    |  portrait | speech bubble  |
 *   |                                    |  five buttons              |
 *   | Clear  speed: Step Slow Fast Now   +----------------------------+
 *   | the command line                   | Program  style  Run  Stop  |
 *   | the log                            | the program editor         |
 *   +------------------------------------+----------------------------+
 *
 * Over all of it a card may lie (the lesson list, the help page, a
 * question): it takes every press while it is there. */
#ifndef RIO_LOGO_LAYOUT_H
#define RIO_LOGO_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define LAYOUT_W 1180
#define LAYOUT_H 648
#define LAYOUT_TOP 48 /* under the window's tab and the menu bar */

#define LAYOUT_FIELD_W 640
#define LAYOUT_FIELD_H 400
#define LAYOUT_SPEEDS 4u
#define LAYOUT_TUTOR_BUTTONS 5u
#define LAYOUT_STYLES 2u
#define LAYOUT_LOG_ROWS 6u
#define LAYOUT_ROW 18        /* a line of the log and of the editor */
#define LAYOUT_EDITOR_ROWS 13u
#define LAYOUT_EDITOR_PITCH 8 /* pixels a character in the editor */
#define LAYOUT_GUTTER 34      /* the editor's line numbers */
#define LAYOUT_BUBBLE_ROWS 11u
#define LAYOUT_BUBBLE_ROW 19
#define LAYOUT_CARD_LESSONS 24u
#define LAYOUT_ANSWERS 2u

enum layout_part {
    PART_NONE,
    PART_FIELD,
    PART_CLEAR,
    PART_SPEED,        /* index: 0 step by step, 1 slow, 2 fast, 3 at once */
    PART_NEXT_STEP,
    PART_CMDLINE,
    PART_LOG,
    PART_TUTOR_BUTTON, /* index: which of the five */
    PART_STYLE,        /* index: 0 classic, 1 C-like */
    PART_RUN,
    PART_STOP,
    PART_EDITOR,
    PART_CARD_CLOSE,   /* on a card */
    PART_CARD_LESSON,  /* index: the lesson's row on the lesson list */
    PART_CARD_ANSWER,  /* index: 0 the first answer (yes), 1 the second (no) */
    PART_CARD,         /* the card itself, nothing on it */
    PARTS
};

struct layout_hit {
    enum layout_part part;
    uint32_t index;
};

/* Where a part stands; no width for a part or an index there is none of. */
struct canvas_rect layout_box(enum layout_part part, uint32_t index);

/* The part of the window (no card lying over it) at a place. */
struct layout_hit layout_at(int32_t x, int32_t y);

/* The tutor's panel, and in it the title's line, the portrait and the speech bubble. */
struct canvas_rect layout_tutor(void);
struct canvas_rect layout_title(void);
struct canvas_rect layout_portrait(void);
struct canvas_rect layout_bubble(void);

/* The card that lies over the window: `large` for the lesson list and the help page, small for a question. */
struct canvas_rect layout_card(bool large);

/* Where a part of a card stands: PART_CARD_CLOSE, PART_CARD_LESSON, PART_CARD_ANSWER, or PART_CARD for the card. */
struct canvas_rect layout_card_part(bool large, enum layout_part part, uint32_t index);

/* What of a card is at a place: its close box, a lesson's row (of `lessons`), an answer, the card, or PART_NONE outside it. */
struct layout_hit layout_card_at(bool large, uint32_t lessons, int32_t x, int32_t y);

/* The editor's line and column (in characters) at a place inside its box, counted from the first line shown. */
void layout_editor_cell(int32_t x, int32_t y, uint32_t *row, uint32_t *column);

#endif
