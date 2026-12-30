/* keys — what a key types (the editor): X11 keysyms, as the display server
 * hands them to a window, to the UTF-8 they put in the text. Pure. */
#ifndef RIO_EDIT_KEYS_H
#define RIO_EDIT_KEYS_H

#include <stdint.h>

#define KEY_BACKSPACE 0xff08u
#define KEY_TAB 0xff09u
#define KEY_BACK_TAB 0xfe20u /* Tab with Shift, as X11 names it (ISO_Left_Tab) */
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
#define KEY_F3 0xffc0u
#define KEY_SHIFT_L 0xffe1u
#define KEY_SHIFT_R 0xffe2u
#define KEY_CONTROL_L 0xffe3u
#define KEY_CONTROL_R 0xffe4u
#define KEY_DELETE 0xffffu

/* The character a key types, as UTF-8 into `out`: how many bytes, 0 for a
 * key that types nothing (a function key, a modifier, a control code). A
 * keysym below 0x100 is Latin-1's character; 0x01000000 and up carries a
 * Unicode code point in its low bits. */
uint32_t keys_text(uint32_t keysym, char out[4]);

/* A letter's keysym in lower case (Control with C and with c are one
 * shortcut); any other keysym as it is. */
uint32_t keys_lower(uint32_t keysym);

#endif
