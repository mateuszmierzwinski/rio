#include "keys.h"

#include <stdbool.h>

#define KEYSYM_UNICODE 0x01000000u

static bool is_character(uint32_t cp) {
    return cp >= 0x20u && cp != 0x7fu && !(cp >= 0x80u && cp < 0xa0u) && !(cp >= 0xd800u && cp <= 0xdfffu) && cp <= 0x10ffffu;
}

/* The code point a key types, or 0. */
static uint32_t code_point_of(uint32_t keysym) {
    if (keysym <= 0xffu) {
        return is_character(keysym) ? keysym : 0;
    }
    if (keysym >= KEYSYM_UNICODE + 0x100u && keysym <= KEYSYM_UNICODE + 0x10ffffu) {
        return is_character(keysym - KEYSYM_UNICODE) ? keysym - KEYSYM_UNICODE : 0;
    }
    return 0;
}

uint32_t keys_text(uint32_t keysym, char out[5]) {
    static const uint8_t lead[4] = {0x00u, 0xc0u, 0xe0u, 0xf0u};
    uint32_t cp = code_point_of(keysym);
    uint32_t more = cp < 0x80u ? 0u : cp < 0x800u ? 1u : cp < 0x10000u ? 2u : 3u;
    out[0] = '\0';
    if (cp == 0) {
        return 0;
    }
    out[0] = (char)(lead[more] | (uint8_t)(cp >> (6u * more)));
    for (uint32_t i = 1; i <= more; i++) {
        out[i] = (char)(0x80u | ((cp >> (6u * (more - i))) & 0x3fu));
    }
    out[more + 1u] = '\0';
    return more + 1u;
}

uint32_t keys_lower(uint32_t keysym) {
    return keysym >= 'A' && keysym <= 'Z' ? keysym + ('a' - 'A') : keysym;
}

uint32_t keys_utf8_length(char first) {
    uint8_t b = (uint8_t)first;
    return b >= 0xf0u ? 4u : b >= 0xe0u ? 3u : b >= 0xc0u ? 2u : 1u;
}
