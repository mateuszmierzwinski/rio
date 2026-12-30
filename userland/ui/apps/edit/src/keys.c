#include "keys.h"

#include "utf8.h"

#define KEYSYM_UNICODE 0x01000000u

uint32_t keys_text(uint32_t keysym, char out[4]) {
    uint32_t cp = 0;
    if ((keysym >= 0x20u && keysym <= 0x7eu) || (keysym >= 0xa0u && keysym <= 0xffu)) {
        cp = keysym;
    } else if (keysym >= KEYSYM_UNICODE + 0xa0u && keysym <= KEYSYM_UNICODE + 0x10ffffu) {
        cp = keysym - KEYSYM_UNICODE;
    }
    return cp != 0 ? utf8_encode(cp, out) : 0;
}

uint32_t keys_lower(uint32_t keysym) {
    return keysym >= 'A' && keysym <= 'Z' ? keysym + ('a' - 'A') : keysym;
}
