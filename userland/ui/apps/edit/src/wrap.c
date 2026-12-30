#include "wrap.h"

#include <math.h>
#include <stdbool.h>

#include "utf8.h"

/* The row being filled as the line is walked. */
struct pen {
    uint32_t start;   /* the row's first byte */
    float x;          /* where the pen is */
    uint32_t break_at; /* after the last blank of this row: where it may end; `start` when there is none */
    float break_x;    /* the pen there */
    uint32_t rows;
};

static bool is_blank(char c) {
    return c == ' ' || c == '\t';
}

float wrap_advance(const struct wrap_text *t, uint32_t at, float x, uint32_t *bytes) {
    (void)utf8_decode(t->text + at, t->n - at, bytes);
    if (t->text[at] == '\t' && t->tab > 0.0f) {
        return (floorf(x / t->tab) + 1.0f) * t->tab;
    }
    return x + t->measure(t->ctx, t->text, at, *bytes);
}

static void emit(struct wrap_row *row, uint32_t room, struct pen *p, uint32_t end) {
    if (p->rows < room) {
        row[p->rows] = (struct wrap_row){p->start, end};
    }
    p->rows++;
}

/* The row ended before the character at `at`, which did not fit: after its
 * last blank when it has one (the word begun there goes to the next row
 * with the width it has so far), else right here. */
static void end_row(const struct wrap_text *t, struct wrap_row *row, uint32_t room, struct pen *p, uint32_t at) {
    bool at_blank = p->break_at > p->start;
    uint32_t cut = at_blank ? p->break_at : at;
    emit(row, room, p, cut);
    p->x = t->indent + (at_blank ? p->x - p->break_x : 0.0f);
    p->start = cut, p->break_at = cut;
}

/* Whether the character at `at` is the one space after a word: it may stand
 * past the row's edge, so that the word before it need not leave the row. */
static bool hangs(const struct wrap_text *t, uint32_t at) {
    return t->text[at] == ' ' && at > 0 && t->text[at - 1u] != ' ';
}

uint32_t wrap_rows(const struct wrap_text *t, struct wrap_row *row, uint32_t room) {
    struct pen p = {0};
    uint32_t bytes = 1;
    for (uint32_t at = 0; at < t->n; at += bytes) {
        float after = wrap_advance(t, at, p.x, &bytes);
        while (after > t->width && at > p.start && !hangs(t, at)) {
            end_row(t, row, room, &p, at);
            after = wrap_advance(t, at, p.x, &bytes);
        }
        p.x = after;
        if (is_blank(t->text[at])) {
            p.break_at = at + bytes, p.break_x = p.x;
        }
    }
    emit(row, room, &p, t->n);
    return p.rows;
}

float wrap_row_x(const struct wrap_text *t, struct wrap_row row) {
    return row.start == 0 ? 0.0f : t->indent;
}

float wrap_x(const struct wrap_text *t, struct wrap_row row, uint32_t at) {
    float x = wrap_row_x(t, row);
    uint32_t bytes = 1;
    for (uint32_t i = row.start; i < at && i < row.end; i += bytes) {
        x = wrap_advance(t, i, x, &bytes);
    }
    return x;
}

uint32_t wrap_at(const struct wrap_text *t, struct wrap_row row, float x) {
    float before = wrap_row_x(t, row);
    uint32_t bytes = 1;
    for (uint32_t i = row.start; i < row.end; i += bytes) {
        float after = wrap_advance(t, i, before, &bytes);
        if (x < (before + after) / 2.0f) {
            return i;
        }
        before = after;
    }
    return row.end;
}
