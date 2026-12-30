/* findbar — the bar under the text where words to find, and words to put
 * in their place, are typed: where its parts stand and which of them a
 * press is on. One row to find, a second when replacing. Its picture is
 * the window's (paint.h). Pure. */
#ifndef RIO_EDIT_FINDBAR_H
#define RIO_EDIT_FINDBAR_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define FINDBAR_ROW 34 /* a row's height */

enum findbar_part {
    FINDBAR_NOTHING,
    FINDBAR_FIND,        /* the box the words to find are typed in */
    FINDBAR_COUNT,       /* "3 of 17": only shown */
    FINDBAR_PREVIOUS,
    FINDBAR_NEXT,
    FINDBAR_CASE,        /* whether capitals count */
    FINDBAR_CLOSE,
    FINDBAR_REPLACEMENT, /* the box the words to put in are typed in: the second row from here on */
    FINDBAR_REPLACE,
    FINDBAR_REPLACE_ALL,
    FINDBAR_PARTS,
};

/* The bar's height: nothing when shut, a row, or two when replacing. */
int32_t findbar_height(bool open, bool replacing);

/* Where a part stands in a bar at `bar` (of no size for FINDBAR_NOTHING). */
struct canvas_rect findbar_rect(struct canvas_rect bar, enum findbar_part part);

/* The part that can be pressed under the point, or FINDBAR_NOTHING; the second row's only when replacing. */
enum findbar_part findbar_at(struct canvas_rect bar, bool replacing, int32_t x, int32_t y);

/* A part's words: a button's face, or the name written before a box. */
const char *findbar_label(enum findbar_part part);

#endif
