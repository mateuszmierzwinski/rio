#include "select.h"

#include <stdlib.h>
#include <string.h>

bool selection_over(struct selection *s, uint32_t rows) {
    free(s->on);
    s->on = rows != 0 ? calloc(rows, 1) : NULL;
    s->rows = s->on != NULL ? rows : 0;
    s->anchor = 0, s->count = 0;
    return s->rows == rows;
}

void selection_free(struct selection *s) {
    free(s->on);
    s->on = NULL, s->rows = 0, s->anchor = 0, s->count = 0;
}

static void set_all(struct selection *s, uint8_t on) {
    if (s->rows != 0) {
        memset(s->on, on, s->rows);
    }
    s->count = on != 0 ? s->rows : 0;
}

void selection_none(struct selection *s) {
    set_all(s, 0);
}

void selection_all(struct selection *s) {
    set_all(s, 1);
}

static void set_row(struct selection *s, uint32_t row, uint8_t on) {
    s->count += (uint32_t)on - s->on[row];
    s->on[row] = on;
}

static void select_range(struct selection *s, uint32_t from, uint32_t to) {
    uint32_t low = from < to ? from : to, high = from < to ? to : from;
    for (uint32_t row = low; row <= high; row++) {
        set_row(s, row, 1);
    }
}

void selection_click(struct selection *s, uint32_t row, bool control, bool shift) {
    if (row >= s->rows) {
        return;
    }
    if (shift) {
        if (!control) {
            set_all(s, 0);
        }
        select_range(s, s->anchor < s->rows ? s->anchor : row, row);
        return;
    }
    if (control) {
        set_row(s, row, s->on[row] != 0 ? 0 : 1);
    } else {
        set_all(s, 0);
        set_row(s, row, 1);
    }
    s->anchor = row;
}

bool selection_has(const struct selection *s, uint32_t row) {
    return row < s->rows && s->on[row] != 0;
}
