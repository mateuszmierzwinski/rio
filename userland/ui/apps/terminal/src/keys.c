#include "keys.h"

#include <stddef.h>
#include <string.h>

/* The keys that send a fixed sequence. */
static const struct {
    uint32_t keysym;
    const char *bytes;
} fixed[] = {
    {0xff0du, "\r"},      {0xff8du, "\r"},      {0xff08u, "\x7f"},    {0xff09u, "\t"},
    {0xff1bu, "\x1b"},    {0xff51u, "\x1b[D"},  {0xff52u, "\x1b[A"},  {0xff53u, "\x1b[C"},
    {0xff54u, "\x1b[B"},  {0xff50u, "\x1b[H"},  {0xff57u, "\x1b[F"},  {0xff55u, "\x1b[5~"},
    {0xff56u, "\x1b[6~"}, {0xffffu, "\x1b[3~"}, {0xff63u, "\x1b[2~"},
};

static uint32_t copy(const char *bytes, char *out) {
    uint32_t n = (uint32_t)strlen(bytes);
    memcpy(out, bytes, n);
    return n;
}

/* A printable ASCII key with control held: its control code, or itself. */
static char controlled(uint32_t keysym) {
    if (keysym == '?') {
        return 0x7f;
    }
    if (keysym == ' ') {
        return 0;
    }
    return (keysym >= '@' && keysym <= '_') || (keysym >= 'a' && keysym <= 'z') ? (char)(keysym & 0x1fu) : (char)keysym;
}

uint32_t keys_bytes(uint32_t keysym, bool control, char *out) {
    if (keysym >= 0x20u && keysym < 0x7fu) {
        out[0] = control ? controlled(keysym) : (char)keysym;
        return 1;
    }
    if (keysym >= 0xa0u && keysym <= 0xffu) { /* Latin-1, as UTF-8 */
        out[0] = (char)(0xc0u | (keysym >> 6)), out[1] = (char)(0x80u | (keysym & 0x3fu));
        return 2;
    }
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        if (fixed[i].keysym == keysym) {
            return copy(fixed[i].bytes, out);
        }
    }
    return 0;
}
