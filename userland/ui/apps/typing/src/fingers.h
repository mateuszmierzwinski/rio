/* fingers: which finger presses which key on a US keyboard, and with which
 * Shift. The whole program takes its fingers and their colours from here,
 * so a finger has one colour on the keys, on the hands and in the words.
 * Pure. */
#ifndef RIO_TYPING_FINGERS_H
#define RIO_TYPING_FINGERS_H

#include <stdbool.h>
#include <stdint.h>

#define FINGERS_ROWS 4u /* the rows of keys that type a character, from the digits down */

enum finger {
    FINGER_LEFT_LITTLE, FINGER_LEFT_RING, FINGER_LEFT_MIDDLE, FINGER_LEFT_INDEX, FINGER_LEFT_THUMB,
    FINGER_RIGHT_THUMB, FINGER_RIGHT_INDEX, FINGER_RIGHT_MIDDLE, FINGER_RIGHT_RING, FINGER_RIGHT_LITTLE,
    FINGERS,
};

enum shift_key { SHIFT_NONE, SHIFT_LEFT, SHIFT_RIGHT };

/* How one character is typed. */
struct fingering {
    char base;            /* what its key types without Shift */
    enum finger finger;
    enum shift_key shift; /* the Shift to hold: the one of the other hand */
};

struct finger_rgb {
    uint8_t r, g, b;
};

/* The characters of one row of keys, left to right, plain or with Shift
 * held. NULL for a row there is none of. */
const char *fingers_row(uint32_t row, bool shifted);

/* How `ch` is typed. False for a character no key of the layout types. */
bool fingers_for(char ch, struct fingering *out);

bool fingers_is_left(enum finger finger);

/* The finger that holds a Shift key: the little finger of its hand. */
enum finger fingers_of_shift(enum shift_key shift);

/* A finger's colour, the same wherever it is shown; grey for no finger. */
struct finger_rgb fingers_colour(enum finger finger);

/* "left index finger", "right thumb"; "" for no finger. */
const char *fingers_name(enum finger finger);

#endif
