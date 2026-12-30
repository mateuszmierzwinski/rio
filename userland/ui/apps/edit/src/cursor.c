#include "cursor.h"

#include <stdbool.h>

#include "utf8.h"

enum sort { SORT_WORD, SORT_BLANK, SORT_OTHER };

static enum sort sort_of(char byte) {
    unsigned char c = (unsigned char)byte;
    if (c >= 0x80u || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        return SORT_WORD;
    }
    return c == ' ' || c == '\t' ? SORT_BLANK : SORT_OTHER;
}

/* The first position from `at` on whose byte is (or is not, as `wanted` says) of the sort. */
static uint32_t forward_until(const struct buffer *b, uint32_t at, enum sort sort, bool wanted) {
    while (at < b->length && (sort_of(buffer_byte(b, at)) == sort) != wanted) {
        at++;
    }
    return at;
}

/* The last position from `at` back whose byte before it is (or is not) of the sort. */
static uint32_t back_until(const struct buffer *b, uint32_t at, enum sort sort, bool wanted) {
    while (at > 0 && (sort_of(buffer_byte(b, at - 1u)) == sort) != wanted) {
        at--;
    }
    return at;
}

uint32_t cursor_snap(const struct buffer *b, uint32_t at) {
    at = at < b->length ? at : b->length;
    while (at > 0 && at < b->length && utf8_is_tail(buffer_byte(b, at))) {
        at--;
    }
    return at;
}

uint32_t cursor_next(const struct buffer *b, uint32_t at) {
    if (at >= b->length) {
        return b->length;
    }
    at++;
    while (at < b->length && utf8_is_tail(buffer_byte(b, at))) {
        at++;
    }
    return at;
}

uint32_t cursor_prev(const struct buffer *b, uint32_t at) {
    at = at < b->length ? at : b->length;
    return at == 0 ? 0 : cursor_snap(b, at - 1u);
}

uint32_t cursor_word_right(const struct buffer *b, uint32_t at) {
    return forward_until(b, forward_until(b, at, SORT_WORD, true), SORT_WORD, false);
}

uint32_t cursor_word_left(const struct buffer *b, uint32_t at) {
    at = at < b->length ? at : b->length;
    return back_until(b, back_until(b, at, SORT_WORD, true), SORT_WORD, false);
}

void cursor_word_at(const struct buffer *b, uint32_t at, uint32_t *from, uint32_t *to) {
    enum sort sort;
    at = cursor_snap(b, at);
    sort = sort_of(buffer_byte(b, at));
    if (at >= b->length || buffer_byte(b, at) == '\n') {
        *from = at, *to = at; /* a line's end: nothing to take */
        return;
    }
    if (sort == SORT_OTHER) {
        *from = at, *to = cursor_next(b, at);
        return;
    }
    *from = back_until(b, at, sort, false);
    *to = forward_until(b, at, sort, false);
}

uint32_t cursor_column(const struct buffer *b, uint32_t at) {
    uint32_t column = 0;
    at = at < b->length ? at : b->length;
    for (uint32_t i = buffer_line_start(b, buffer_line_of(b, at)); i < at; i++) {
        column += utf8_is_tail(buffer_byte(b, i)) ? 0u : 1u;
    }
    return column;
}

#define COUNTED_AT_ONCE 4096u

uint32_t cursor_characters(const struct buffer *b, uint32_t from, uint32_t to) {
    char block[COUNTED_AT_ONCE];
    uint32_t count = 0;
    to = to < b->length ? to : b->length;
    while (from < to) {
        uint32_t n = buffer_copy(b, from, to - from < COUNTED_AT_ONCE ? to - from : COUNTED_AT_ONCE, block);
        for (uint32_t i = 0; i < n; i++) {
            count += utf8_is_tail(block[i]) ? 0u : 1u;
        }
        from += n;
    }
    return count;
}
