/* wrap — a line of text broken into the rows that fit a width (word wrap).
 *
 * The caller says how wide each character is (a measure function: fonts are
 * its business), how wide a row may be, where a tab's stops are, and how far
 * in the rows after the first begin (a list item's text hangs under its
 * first row's text). A row ends after the last blank that fits (the one
 * space after a word may stand past the edge); a word
 * longer than a row is cut where the row is full; a character wider than a
 * row has a row to itself. Every row holds at least one character, but for
 * an empty line, which is one empty row. Pure, and one pass over the line. */
#ifndef RIO_EDIT_WRAP_H
#define RIO_EDIT_WRAP_H

#include <stdint.h>

/* How far the pen moves over the character of `bytes` bytes at `at` of `text`. */
typedef float (*wrap_measure)(void *ctx, const char *text, uint32_t at, uint32_t bytes);

struct wrap_text {
    const char *text; /* one line, without its line end; UTF-8 */
    uint32_t n;
    float width;  /* a row's */
    float indent; /* where the rows after the first begin */
    float tab;    /* the distance between a tab's stops; 0 or less: a tab is measured as a character */
    wrap_measure measure;
    void *ctx;
};

/* Bytes `start` up to, not with, `end` of the line. */
struct wrap_row {
    uint32_t start, end;
};

/* The line's rows into `row` (the first `room` of them): how many rows it
 * has, which may be more than the room. */
uint32_t wrap_rows(const struct wrap_text *t, struct wrap_row *row, uint32_t room);

/* The pen after the character at `at` when it stood at `x` before it, and in
 * `*bytes` how long that character is: a tab goes on to the next stop. */
float wrap_advance(const struct wrap_text *t, uint32_t at, float x, uint32_t *bytes);

/* Where a row begins: 0 for the line's first, the indent for the others. */
float wrap_row_x(const struct wrap_text *t, struct wrap_row row);

/* Where position `at` of the row lies, from the line's left edge. */
float wrap_x(const struct wrap_text *t, struct wrap_row row, uint32_t at);

/* The position in the row nearest to `x`: before a character when x is left
 * of its middle. The row's end when x is past its last character. */
uint32_t wrap_at(const struct wrap_text *t, struct wrap_row row, float x);

#endif
