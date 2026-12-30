#include "utf8.h"

#include <string.h>

/* How many bytes a character has by its first byte; 0 for a byte that begins none. */
static uint32_t length_by_lead(unsigned char lead) {
    if (lead < 0x80u) {
        return 1;
    }
    if ((lead & 0xe0u) == 0xc0u) {
        return 2;
    }
    if ((lead & 0xf0u) == 0xe0u) {
        return 3;
    }
    return (lead & 0xf8u) == 0xf0u ? 4 : 0;
}

/* Whether a code point may be written in `bytes` bytes: the shortest form only, no surrogate, no more than U+10FFFF. */
static bool is_scalar_in_shortest_form(uint32_t cp, uint32_t bytes) {
    static const uint32_t least[5] = {0, 0, 0x80u, 0x800u, 0x10000u};
    return cp >= least[bytes] && cp <= 0x10ffffu && (cp < 0xd800u || cp > 0xdfffu);
}

/* The well-formed character at `s`: its bytes and its code point, or 0 bytes. */
static uint32_t sequence(const unsigned char *s, size_t left, uint32_t *cp) {
    uint32_t bytes = length_by_lead(s[0]);
    if (bytes == 0 || bytes > left) {
        return 0;
    }
    *cp = bytes == 1 ? s[0] : (uint32_t)s[0] & (0xffu >> (bytes + 1u));
    for (uint32_t i = 1; i < bytes; i++) {
        if ((s[i] & 0xc0u) != 0x80u) {
            return 0;
        }
        *cp = (*cp << 6) | (s[i] & 0x3fu);
    }
    return is_scalar_in_shortest_form(*cp, bytes) ? bytes : 0;
}

bool utf8_valid(const char *text, size_t n) {
    const unsigned char *s = (const unsigned char *)text;
    size_t at = 0;
    while (at < n) {
        uint32_t cp, bytes = s[at] < 0x80u ? 1u : sequence(s + at, n - at, &cp);
        if (bytes == 0) {
            return false;
        }
        at += bytes;
    }
    return true;
}

bool utf8_has_nul(const char *text, size_t n) {
    return n != 0 && memchr(text, '\0', n) != NULL;
}

uint32_t utf8_decode(const char *text, size_t n, uint32_t *bytes) {
    uint32_t cp = 0;
    *bytes = sequence((const unsigned char *)text, n, &cp);
    if (*bytes == 0) {
        *bytes = 1;
        return UTF8_REPLACEMENT;
    }
    return cp;
}

uint32_t utf8_encode(uint32_t cp, char out[4]) {
    uint32_t bytes = cp < 0x80u ? 1u : cp < 0x800u ? 2u : cp < 0x10000u ? 3u : 4u;
    static const unsigned char lead[5] = {0, 0, 0xc0u, 0xe0u, 0xf0u};
    if (!is_scalar_in_shortest_form(cp, bytes)) {
        return 0;
    }
    for (uint32_t i = bytes - 1u; i > 0; i--) {
        out[i] = (char)(0x80u | (cp & 0x3fu));
        cp >>= 6;
    }
    out[0] = (char)(lead[bytes] | cp);
    return bytes;
}

bool utf8_is_tail(char byte) {
    return ((unsigned char)byte & 0xc0u) == 0x80u;
}

size_t utf8_cut(const char *text, size_t n) {
    size_t start = n;
    uint32_t cp;
    while (start > 0 && n - start < 4u && utf8_is_tail(text[start - 1u])) {
        start--;
    }
    if (start == 0 || sequence((const unsigned char *)text + start - 1u, n - start + 1u, &cp) != 0) {
        return n;
    }
    return start - 1u;
}
