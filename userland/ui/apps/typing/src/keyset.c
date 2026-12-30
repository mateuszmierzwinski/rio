#include "keyset.h"

#include <stddef.h>

bool keyset_is_key(char ch) {
    return ch >= KEYSET_FIRST && ch <= KEYSET_LAST;
}

void keyset_add(struct keyset *set, char ch) {
    if (keyset_is_key(ch)) {
        set->bits[(uint32_t)ch / 64u] |= (uint64_t)1 << ((uint32_t)ch % 64u);
    }
}

void keyset_add_text(struct keyset *set, const char *text) {
    for (size_t i = 0; text != NULL && text[i] != '\0'; i++) {
        keyset_add(set, text[i]);
    }
}

bool keyset_has(const struct keyset *set, char ch) {
    return keyset_is_key(ch) && ((set->bits[(uint32_t)ch / 64u] >> ((uint32_t)ch % 64u)) & 1u) != 0;
}

bool keyset_covers(const struct keyset *set, const char *text) {
    if (text == NULL) {
        return false;
    }
    for (size_t i = 0; text[i] != '\0'; i++) {
        if (!keyset_has(set, text[i])) {
            return false;
        }
    }
    return true;
}

uint32_t keyset_count(const struct keyset *set) {
    uint32_t count = 0;
    for (int ch = KEYSET_FIRST; ch <= KEYSET_LAST; ch++) {
        count += keyset_has(set, (char)ch) ? 1u : 0u;
    }
    return count;
}
