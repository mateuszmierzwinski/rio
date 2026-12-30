/* keyboard: the keys of a US ANSI keyboard as the tutor draws them: five
 * rows fifteen keys wide, each key with its place, what it types and the
 * finger that presses it. Pure: the places are worked out from the rows of
 * fingers.h, in quarters of a key. */
#ifndef RIO_TYPING_KEYBOARD_H
#define RIO_TYPING_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "fingers.h"

#define KEYBOARD_KEYS 61u
#define KEYBOARD_ROWS 5
#define KEYBOARD_QUARTERS 60 /* a row's width: fifteen keys, in quarters of a key */
#define KEYBOARD_NONE (-1)

enum key_kind { KEY_TYPES, KEY_SHIFT_LEFT, KEY_SHIFT_RIGHT, KEY_SPACE_BAR, KEY_NAMED };

struct key_cap {
    enum key_kind kind;
    char base, shifted;   /* what it types, for KEY_TYPES and the space bar; 0 otherwise */
    const char *name;     /* a named key's word ("Tab"); NULL otherwise */
    enum finger finger;   /* FINGERS for a key the course gives no finger */
    uint8_t row;
    uint8_t at, width;    /* in quarters of a key, from the row's left */
};

/* Key `index` of the board, rows from the top, each left to right. NULL past the last. */
const struct key_cap *keyboard_key(uint32_t index);

/* Which key types `base` without Shift (a space: the space bar), or KEYBOARD_NONE. */
int32_t keyboard_find(char base);

/* Which key is this Shift, or KEYBOARD_NONE for SHIFT_NONE. */
int32_t keyboard_find_shift(enum shift_key shift);

/* A key's place on a board drawn in `board`, a pixel of air around it. */
struct canvas_rect keyboard_place(const struct key_cap *key, struct canvas_rect board);

#endif
