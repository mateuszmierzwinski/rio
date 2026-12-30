/* select: which rows of the list are selected, and what a click does to
 * that: a plain click selects one row, with Control it adds or takes away
 * one, with Shift it selects from the row clicked before to this one, and
 * Control+A selects all. Pure. */
#ifndef RIO_ARCHIVE_SELECT_H
#define RIO_ARCHIVE_SELECT_H

#include <stdbool.h>
#include <stdint.h>

struct selection {
    uint8_t *on;     /* one byte a row: 1 selected */
    uint32_t rows;
    uint32_t anchor; /* the row a range starts from */
    uint32_t count;  /* how many are selected */
};

/* A selection over `rows` rows with none selected, whatever it was before.
 * False, and a selection over no rows, without memory. */
bool selection_over(struct selection *s, uint32_t rows);
void selection_free(struct selection *s);

void selection_none(struct selection *s);
void selection_all(struct selection *s);

/* A click on `row` with these keys held. A row past the end does nothing.
 * Shift with Control adds the range to what is selected. */
void selection_click(struct selection *s, uint32_t row, bool control, bool shift);

bool selection_has(const struct selection *s, uint32_t row);

#endif
