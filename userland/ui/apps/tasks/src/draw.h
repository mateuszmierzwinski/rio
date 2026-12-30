/* draw — the task manager's few shapes on a canvas (plan E4.20): a titled
 * group, a bar, a chart of a history, and a table with a chosen row and a
 * scroll position. Geometry that the pointer also needs (which row lies at
 * a point, how many rows fit) is here beside the drawing, so that the two
 * cannot disagree. */
#ifndef RIO_TASKS_DRAW_H
#define RIO_TASKS_DRAW_H

#include <stdint.h>

#include "canvas.h"
#include "pages.h"
#include "text.h"

#define DRAW_ROW 22        /* a table's row */
#define DRAW_HEAD 30       /* a table's line of titles */
#define DRAW_NO_ROW UINT32_MAX

struct draw {
    struct canvas *canvas;
    const struct canvas_font *font;
};

canvas_color draw_accent(void); /* titles, bars, a chart's line */
canvas_color draw_card(void);   /* the sheet a tab's content lies on */

void draw_text(const struct draw *d, int32_t x, int32_t y, float px, const char *text, canvas_color ink);
/* The text ending at `right`. */
void draw_text_right(const struct draw *d, int32_t right, int32_t y, float px, const char *text, canvas_color ink);

/* A group: its title in the accent above a framed box. The box inside it is returned. */
struct canvas_rect draw_group(const struct draw *d, struct canvas_rect r, const char *title);

/* A track with `permille` of it filled from the left. */
void draw_bar(const struct draw *d, struct canvas_rect r, uint32_t permille);

/* A history as filled columns under a line, `top` the value at the chart's upper edge; the two
 * labels stand left of the upper and lower edge. */
void draw_chart(const struct draw *d, struct canvas_rect r, const struct pages_history *h, uint16_t top,
                const char *upper, const char *lower);

/* How many rows of a table fit in `r` under its titles. */
uint32_t draw_table_fits(struct canvas_rect r);
/* The row of the table at window row `y`, `first` being the first row shown; DRAW_NO_ROW outside the rows. */
uint32_t draw_table_row_at(struct canvas_rect r, int32_t y, uint32_t first);
/* The table in `r` from row `first`, row `chosen` picked out, with a thumb at the right when not all fit. */
/* The column whose title is at (x, y) of a table drawn in r; DRAW_NO_ROW off the line of titles. */
uint32_t draw_table_column_at(struct canvas_rect r, const struct pages_table *t, int32_t x, int32_t y);
void draw_table(const struct draw *d, struct canvas_rect r, const struct pages_table *t, uint32_t first, uint32_t chosen);

#endif
