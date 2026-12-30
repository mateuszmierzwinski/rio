/* aid: what the drawn keyboard and hands light up for a character, or for
 * all the keys of a lesson: the keys, the Shift keys, the fingers. Pure. */
#ifndef RIO_TYPING_AID_H
#define RIO_TYPING_AID_H

#include <stdbool.h>
#include <stdint.h>

#include "fingers.h"
#include "keyset.h"

struct aid {
    struct keyset keys;            /* the keys to light, by what they type without Shift */
    bool shift_left, shift_right;  /* the Shift keys to light */
    uint32_t fingers;              /* the fingers to light: bit (1 << finger) each */
};

/* Nothing lit. */
struct aid aid_none(void);

/* What `ch` needs added to the aid: its key, its finger, and for a
 * capital or a shifted sign the Shift of the other hand with that hand's
 * little finger. A character no key types adds nothing. */
void aid_add(struct aid *aid, char ch);

/* The aid for every character of a text. NULL lights nothing. */
struct aid aid_for_text(const char *text);

bool aid_lights_finger(const struct aid *aid, enum finger finger);

#endif
