/* keys: what a key types. The desktop hands a window X11's key numbers:
 * Latin-1 is its own code point, anything else of Unicode is 0x01000000
 * above it. Pure. */
#ifndef RIO_LOGO_KEYS_H
#define RIO_LOGO_KEYS_H

#include <stdint.h>

#define KEY_BACKSPACE 0xff08u
#define KEY_TAB 0xff09u
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_HOME 0xff50u
#define KEY_LEFT 0xff51u
#define KEY_UP 0xff52u
#define KEY_RIGHT 0xff53u
#define KEY_DOWN 0xff54u
#define KEY_PAGE_UP 0xff55u
#define KEY_PAGE_DOWN 0xff56u
#define KEY_END 0xff57u
#define KEY_KEYPAD_ENTER 0xff8du
#define KEY_F1 0xffbeu
#define KEY_F5 0xffc2u
#define KEY_SHIFT_L 0xffe1u
#define KEY_SHIFT_R 0xffe2u
#define KEY_CONTROL_L 0xffe3u
#define KEY_CONTROL_R 0xffe4u
#define KEY_DELETE 0xffffu

/* The key's character as UTF-8 with its end, in `out`; how many bytes
 * before the end. 0, with `out` an empty text, for a key that types nothing
 * (Escape, an arrow, a shift) or a number that is no character. */
uint32_t keys_text(uint32_t keysym, char out[5]);

/* A letter's key as its small letter's: what a shortcut is looked up by. */
uint32_t keys_lower(uint32_t keysym);

/* How many bytes the UTF-8 character that begins with this byte has: 1 for a byte that begins none. */
uint32_t keys_utf8_length(char first);

#endif
