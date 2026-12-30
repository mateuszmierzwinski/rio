#include "winlist.h"

#include <stdbool.h>
#include <string.h>

#define PID_MAX 4194304 /* Linux's most */
#define NUMBERS 4

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_blank(char c) {
    return c == ' ' || c == '\t';
}

/* A decimal number at text[*at], before `end`, *at moved past it. False for
 * what is no number, or one further from 0 than `reach`. */
static bool number_at(const char *text, size_t end, size_t *at, int32_t reach, int32_t *value) {
    bool negative = *at < end && text[*at] == '-';
    size_t first = *at + (negative ? 1u : 0u), i = first;
    int64_t v = 0;
    while (i < end && is_digit(text[i]) && v <= reach) {
        v = v * 10 + (text[i] - '0');
        i++;
    }
    if (i == first || v > reach || (i < end && is_digit(text[i]))) {
        return false;
    }
    *at = i;
    *value = (int32_t)(negative ? -v : v);
    return true;
}

int32_t winlist_server_pid(const char *text, size_t n) {
    static const char label[] = "pid: ";
    size_t at = sizeof label - 1u;
    int32_t pid = 0;
    if (text == NULL || n < at || memcmp(text, label, at) != 0 || !number_at(text, n, &at, PID_MAX, &pid)) {
        return 0;
    }
    if (pid < 2 || (at < n && text[at] != '\n')) {
        return 0;
    }
    return pid;
}

/* Where the line that begins at `from` ends: at its newline, or at the text's end. */
static size_t line_end(const char *text, size_t n, size_t from) {
    const char *newline = memchr(text + from, '\n', n - from);
    return newline != NULL ? (size_t)(newline - text) : n;
}

/* A line's four numbers, with blanks between them and nothing else. */
static bool four_numbers(const char *text, size_t from, size_t end, int32_t number[NUMBERS]) {
    size_t at = from;
    for (int k = 0; k < NUMBERS; k++) {
        size_t before = at;
        while (at < end && is_blank(text[at])) {
            at++;
        }
        if ((k > 0 && at == before) || !number_at(text, end, &at, WINLIST_REACH, &number[k])) {
            return false;
        }
    }
    return at == end || (at + 1u == end && text[at] == '\r');
}

/* The part of a rectangle on a screen of width x height; false when none of it is, or it has no size. */
static bool on_screen(const int32_t number[NUMBERS], int32_t width, int32_t height, struct canvas_rect *out) {
    int32_t left = number[0] > 0 ? number[0] : 0, top = number[1] > 0 ? number[1] : 0;
    int32_t right = number[0] + number[2] < width ? number[0] + number[2] : width;
    int32_t bottom = number[1] + number[3] < height ? number[1] + number[3] : height;
    if (number[2] < 1 || number[3] < 1 || right <= left || bottom <= top) {
        return false;
    }
    *out = (struct canvas_rect){left, top, right - left, bottom - top};
    return true;
}

uint32_t winlist_parse(const char *text, size_t n, int32_t width, int32_t height, struct canvas_rect *out, uint32_t room) {
    uint32_t windows = 0, most = room < WINLIST_MAX ? room : WINLIST_MAX;
    int32_t number[NUMBERS];
    for (size_t from = 0, end; text != NULL && from < n && windows < most; from = end + 1u) {
        end = line_end(text, n, from);
        if (end - from <= WINLIST_LINE_MAX && four_numbers(text, from, end, number) &&
            on_screen(number, width, height, &out[windows])) {
            windows++;
        }
    }
    return windows;
}

struct canvas_rect winlist_at(const struct canvas_rect *window, uint32_t windows, int32_t x, int32_t y, int32_t width,
                              int32_t height) {
    for (uint32_t i = 0; window != NULL && i < windows; i++) {
        const struct canvas_rect *w = &window[i];
        if (x >= w->x && y >= w->y && x - w->x < w->w && y - w->y < w->h) {
            return *w;
        }
    }
    return (struct canvas_rect){0, 0, width, height};
}
