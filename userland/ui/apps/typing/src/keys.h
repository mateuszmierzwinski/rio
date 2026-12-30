/* keys: what the desktop says of a key. It sends X11 key numbers with the
 * Shift already worked in: a capital arrives as its own number ('A' is
 * 0x41, '!' is 0x21), so the tutor compares what arrived with what the
 * text wants and never looks at the Shift keys itself. Pure. */
#ifndef RIO_TYPING_KEYS_H
#define RIO_TYPING_KEYS_H

#include <stdint.h>

#define KEY_BACKSPACE 0xff08u
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u
#define KEY_KEYPAD_ENTER 0xff8du

/* The character a key types, for the characters a drill can ask for (a
 * space up to the tilde); 0 for every other key. */
char keys_character(uint32_t keysym);

#endif
