/* keys — the bytes a key sends down the pty (the Terminal program): X11
 * keysyms, as displayd hands them to a window, as an xterm sends them. Pure. */
#ifndef RIO_TERMINAL_KEYS_H
#define RIO_TERMINAL_KEYS_H

#include <stdbool.h>
#include <stdint.h>

#define KEYS_BYTES_MAX 8u

#define KEYSYM_CONTROL_L 0xffe3u
#define KEYSYM_CONTROL_R 0xffe4u

/* The bytes of a key going down, into out (room for KEYS_BYTES_MAX): how
 * many, 0 for a key that sends nothing (a modifier, an unknown key). With
 * `control` held, a letter or one of @ [ \ ] ^ _ ? sends its control code. */
uint32_t keys_bytes(uint32_t keysym, bool control, char *out);

#endif
