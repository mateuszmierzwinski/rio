/* kdl_break — see kdl_break.h. */
#include "core/kdl_break.h"

static void start(struct kdl_break *b, const uint8_t *want, uint32_t length) {
    *b = (struct kdl_break){.length = length};
    for (uint32_t i = 0; i < length; i++) {
        b->want[i] = want[i];
    }
}

void kdl_break_default(struct kdl_break *b) {
    static const uint8_t sequence[] = {0x1d, 0x1d, 'k', 'd', 'l'};
    start(b, sequence, sizeof sequence);
}

/* A hexadecimal digit's value, or -1. */
static int digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool kdl_break_configure(struct kdl_break *b, const char *text, size_t len) {
    uint8_t want[KDL_BREAK_MAX];
    kdl_break_default(b);
    if (len == 3 && text[0] == 'o' && text[1] == 'f' && text[2] == 'f') {
        b->length = 0;
        return true;
    }
    if (text == NULL || len % 2u != 0 || len < 4u || len > 2u * KDL_BREAK_MAX) {
        return false; /* one byte would come by in ordinary typing */
    }
    for (size_t i = 0; i < len; i += 2u) {
        int high = digit(text[i]), low = digit(text[i + 1u]);
        if (high < 0 || low < 0) {
            return false;
        }
        want[i / 2u] = (uint8_t)(high * 16 + low);
    }
    start(b, want, (uint32_t)(len / 2u));
    return true;
}

/* The newest bytes are compared whole, so a sequence that overlaps its own
 * beginning ("^]^]^]kdl") is still found. */
bool kdl_break_byte(struct kdl_break *b, uint8_t byte) {
    bool all = b->length != 0;
    if (b->length == 0) {
        return false;
    }
    for (uint32_t i = 0; i + 1u < b->length; i++) {
        b->last[i] = b->last[i + 1u];
    }
    b->last[b->length - 1u] = byte;
    for (uint32_t i = 0; i < b->length; i++) {
        all = all && b->last[i] == b->want[i];
    }
    if (all) {
        b->last[b->length - 1u] = (uint8_t)~byte; /* once each time it is sent */
    }
    return all;
}
