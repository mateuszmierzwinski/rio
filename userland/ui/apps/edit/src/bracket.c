#include "bracket.h"

#include <string.h>

static const char openers[] = "([{", closers[] = ")]}";

/* The bracket that answers `c` in `*partner` and which way it lies in `*forward`; false when `c` is no bracket. */
static bool partner_of(char c, char *partner, bool *forward) {
    const char *opens = c != '\0' ? strchr(openers, c) : NULL, *closes = c != '\0' ? strchr(closers, c) : NULL;
    if (opens != NULL) {
        *partner = closers[opens - openers], *forward = true;
    } else if (closes != NULL) {
        *partner = openers[closes - closers], *forward = false;
    }
    return opens != NULL || closes != NULL;
}

/* From the bracket at `at`, the position where as many of `partner` as of its own kind have passed; false past the reach. */
static bool walk_to_partner(const struct buffer *b, uint32_t at, char partner, bool forward, uint32_t *found) {
    char own = buffer_byte(b, at);
    uint32_t depth = 0;
    for (uint32_t steps = 0; steps < BRACKET_REACH; steps++) {
        char c = buffer_byte(b, at);
        depth += c == own ? 1u : 0u;
        depth -= c == partner ? 1u : 0u;
        if (depth == 0) {
            *found = at;
            return true;
        }
        if (forward ? at + 1u >= b->length : at == 0) {
            return false;
        }
        at += forward ? 1u : (uint32_t)-1;
    }
    return false;
}

/* Whether a bracket stands at `at` and its partner is found: then both are given. */
static bool match_at(const struct buffer *b, uint32_t at, uint32_t *one, uint32_t *other) {
    char partner = '\0';
    bool forward = true;
    if (at >= b->length || !partner_of(buffer_byte(b, at), &partner, &forward)) {
        return false;
    }
    *one = at;
    return walk_to_partner(b, at, partner, forward, other);
}

bool bracket_match(const struct buffer *b, uint32_t at, uint32_t *one, uint32_t *other) {
    return match_at(b, at, one, other) || (at > 0 && match_at(b, at - 1u, one, other));
}
