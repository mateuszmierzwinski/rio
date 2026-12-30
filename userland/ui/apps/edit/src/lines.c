#include "lines.h"

#include <stdlib.h>
#include <string.h>

static bool is_blank(char c) {
    return c == ' ' || c == '\t';
}

uint32_t lines_leading_blanks(const char *text, uint32_t n) {
    uint32_t count = 0;
    while (count < n && is_blank(text[count])) {
        count++;
    }
    return count;
}

uint32_t lines_tab(bool spaces, uint32_t column, char *out) {
    uint32_t count = spaces ? LINES_INDENT_WIDTH - column % LINES_INDENT_WIDTH : 1u;
    memset(out, spaces ? ' ' : '\t', count);
    return count;
}

static uint32_t count_lines(const char *text, uint32_t n) {
    uint32_t lines = 1;
    for (uint32_t i = 0; i < n; i++) {
        lines += text[i] == '\n' ? 1u : 0u;
    }
    return lines;
}

/* Where the line that begins at `at` ends: at its LF or the text's end. */
static uint32_t line_end(const char *text, uint32_t n, uint32_t at) {
    const char *lf = memchr(text + at, '\n', n - at);
    return lf != NULL ? (uint32_t)(lf - text) : n;
}

char *lines_indented(const char *text, uint32_t n, bool spaces, uint32_t *out_n) {
    uint32_t step = spaces ? LINES_INDENT_WIDTH : 1u, written = 0;
    char *out = malloc((size_t)n + (size_t)count_lines(text, n) * step + 1u);
    for (uint32_t at = 0; out != NULL && at <= n;) {
        uint32_t end = line_end(text, n, at), with_lf = end < n ? end + 1u : end;
        if (end > at) {
            memset(out + written, spaces ? ' ' : '\t', step);
            written += step;
        }
        memcpy(out + written, text + at, with_lf - at);
        written += with_lf - at;
        at = end + 1u;
    }
    *out_n = out != NULL ? written : 0;
    return out;
}

/* How many bytes of the line at `at` are one step of indent: a tab, or its leading spaces up to the width. */
static uint32_t one_step_at(const char *text, uint32_t n, uint32_t at) {
    uint32_t count = 0;
    if (at < n && text[at] == '\t') {
        return 1u;
    }
    while (count < LINES_INDENT_WIDTH && at + count < n && text[at + count] == ' ') {
        count++;
    }
    return count;
}

char *lines_unindented(const char *text, uint32_t n, uint32_t *out_n, uint32_t *first_lost) {
    char *out = malloc((size_t)n + 1u);
    uint32_t written = 0;
    *first_lost = one_step_at(text, n, 0);
    for (uint32_t at = 0; out != NULL && at <= n;) {
        uint32_t end = line_end(text, n, at), with_lf = end < n ? end + 1u : end;
        uint32_t from = at + one_step_at(text, n, at);
        memcpy(out + written, text + from, with_lf - from);
        written += with_lf - from;
        at = end + 1u;
    }
    *out_n = out != NULL ? written : 0;
    return out;
}

uint32_t lines_number(const char *text, uint32_t n, uint32_t lines) {
    uint64_t number = 0;
    uint32_t at = lines_leading_blanks(text, n), digits = 0;
    for (; at < n && text[at] >= '0' && text[at] <= '9'; at++, digits++) {
        number = number < UINT32_MAX ? number * 10u + (uint64_t)(text[at] - '0') : number;
    }
    if (digits == 0 || at + lines_leading_blanks(text + at, n - at) != n) {
        return 0;
    }
    return number < 1u ? 1u : number > lines ? lines : (uint32_t)number;
}
