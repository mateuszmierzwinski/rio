#include "syn_scan.h"

#include <string.h>

void syn_emit(struct syn_sink *sink, uint32_t from, uint32_t to, uint8_t class) {
    if (from < to && class != SYN_TEXT && class < SYN_CLASSES && sink->count < sink->room) {
        sink->span[sink->count++] = (struct span){sink->base + from, sink->base + to, class};
    }
}

bool syn_is_blank(char c) {
    return c == ' ' || c == '\t';
}

bool syn_is_digit(char c) {
    return c >= '0' && c <= '9';
}

bool syn_is_hex(char c) {
    return syn_is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool syn_is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (unsigned char)c >= 0x80u;
}

bool syn_is_word(char c) {
    return syn_is_letter(c) || syn_is_digit(c);
}

bool syn_is_in(const char *set, char c) {
    return set != NULL && c != '\0' && strchr(set, c) != NULL;
}

/* An ASCII capital as its small letter; any other byte as it is. */
static char lowered(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

bool syn_starts(const char *text, uint32_t n, uint32_t at, const char *word, bool any_case) {
    uint32_t i = 0;
    for (; word[i] != '\0'; i++) {
        char c = at + i < n ? text[at + i] : '\0';
        if (at + i >= n || (any_case ? lowered(c) != lowered(word[i]) : c != word[i])) {
            return false;
        }
    }
    return i != 0;
}

uint32_t syn_find(const char *text, uint32_t n, uint32_t from, const char *word, bool any_case) {
    for (uint32_t at = from; at < n; at++) {
        if (syn_starts(text, n, at, word, any_case)) {
            return at;
        }
    }
    return n;
}

uint32_t syn_run(const char *text, uint32_t n, uint32_t at, bool (*is)(char)) {
    while (at < n && is(text[at])) {
        at++;
    }
    return at;
}
