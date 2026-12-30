/* keytext: a key of the keyboard as the text it types, for a label's
 * words. The desktop sends X11's key numbers: Latin-1 is its own code
 * point, anything else of Unicode is 0x01000000 above it. Pure. */
#ifndef RIO_SHOT_KEYTEXT_H
#define RIO_SHOT_KEYTEXT_H

#include <stdint.h>

#define KEY_BACKSPACE 0xff08u
#define KEY_RETURN 0xff0du
#define KEY_KEYPAD_ENTER 0xff8du
#define KEY_ESCAPE 0xff1bu
#define KEY_SHIFT_L 0xffe1u
#define KEY_SHIFT_R 0xffe2u
#define KEY_CONTROL_L 0xffe3u
#define KEY_CONTROL_R 0xffe4u
#define KEY_SPACE 0x20u

/* The key's character as UTF-8 with its end, in `out`; how many bytes
 * before the end. 0, with `out` an empty text, for a key that types
 * nothing (Escape, an arrow, a shift) or a number that is no character. */
uint32_t keytext_of(uint32_t keysym, char out[5]);

/* A letter's key as its small letter's: what a shortcut is looked up by. */
uint32_t keytext_lower(uint32_t keysym);

#endif
