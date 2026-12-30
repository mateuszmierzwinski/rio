#include "wrap.h"

#include <stdbool.h>
#include <string.h>

#define PIECE 256u

int32_t wrap_width(const struct canvas_font *font, float px, const char *text, uint32_t n) {
    char piece[PIECE];
    uint32_t characters = 0;
    n = n >= PIECE ? PIECE - 1u : n;
    if (font != NULL) {
        memcpy(piece, text, n);
        piece[n] = '\0';
        return canvas_text_width(font, px, piece);
    }
    for (uint32_t i = 0; i < n; i++) {
        characters += ((uint8_t)text[i] & 0xc0u) != 0x80u ? 1u : 0u;
    }
    return (int32_t)characters * WRAP_FIXED;
}

/* Where the next character after `at` begins. */
static uint32_t next_character(const char *text, uint32_t at) {
    at++;
    while (((uint8_t)text[at] & 0xc0u) == 0x80u) {
        at++;
    }
    return at;
}

/* How many bytes from `at` make one line: up to a line feed, or the last space before the width runs out. */
static uint32_t line_bytes(const struct canvas_font *font, float px, const char *text, uint32_t at, int32_t width) {
    uint32_t end = at, last_space = 0;
    while (text[end] != '\0' && text[end] != '\n') {
        uint32_t next = next_character(text, end);
        last_space = text[end] == ' ' && end > at ? end : last_space;
        if (next - at >= PIECE - 1u || (wrap_width(font, px, text + at, next - at) > width && end > at)) {
            return last_space > at ? last_space - at : end - at;
        }
        end = next;
    }
    return end - at;
}

uint32_t wrap_text(const struct canvas_font *font, float px, const char *text, int32_t width, struct wrap_line *line,
                   uint32_t room) {
    uint32_t count = 0, at = 0;
    bool after_feed = true;
    while (text[at] != '\0' && count < room) {
        uint32_t n;
        while (!after_feed && text[at] == ' ') {
            at++;
        }
        n = line_bytes(font, px, text, at, width);
        line[count++] = (struct wrap_line){at, n};
        at += n;
        after_feed = text[at] == '\n';
        at += after_feed ? 1u : 0u;
    }
    return count;
}
