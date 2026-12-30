/* layout: where things stand in the archive window, with no window: the
 * menu bar, a row of buttons, the line saying where we are inside the
 * archive, the column titles, the list, the foot line, and the sheet that
 * is laid over them while work runs or something is asked. The same sheet
 * fills the small window that -extract-here and -compress open. Pure. */
#ifndef RIO_ARCHIVE_LAYOUT_H
#define RIO_ARCHIVE_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define LAYOUT_W 780
#define LAYOUT_H 520
#define LAYOUT_W_MIN 560
#define LAYOUT_H_MIN 320
#define LAYOUT_SMALL_W 560 /* the small window, which is all sheet */
#define LAYOUT_SMALL_H 260
#define LAYOUT_TOP 24      /* the window's tab: content starts under it (UI_CONTENT_TOP) */
#define LAYOUT_MENU 24     /* the menu bar's rows (UI_MENU_HEIGHT) */
#define LAYOUT_ROW 24      /* a row of the list */
#define LAYOUT_LINE 20     /* a line of words on the sheet */
#define LAYOUT_SHEET_LINES 8

enum layout_button { BUTTON_OPEN = 0, BUTTON_EXTRACT_ALL = 1, BUTTON_EXTRACT_SELECTED = 2, LAYOUT_BUTTONS = 3 };
enum layout_column { COLUMN_NAME = 0, COLUMN_SIZE = 1, COLUMN_DATE = 2, COLUMN_KIND = 3, LAYOUT_COLUMNS = 4 };

struct layout {
    int32_t w, h; /* the window */
};

/* The size a window is given when `w` x `h` is asked for: not under the least. */
struct layout layout_of(int32_t w, int32_t h);

struct canvas_rect layout_button(const struct layout *l, enum layout_button which);
struct canvas_rect layout_path(const struct layout *l);
struct canvas_rect layout_titles(const struct layout *l);
struct canvas_rect layout_list(const struct layout *l);
struct canvas_rect layout_foot(const struct layout *l);

/* A column's place across the list (x and w; y and h are the titles'). The name takes what the others leave. */
struct canvas_rect layout_column(const struct layout *l, enum layout_column which);

/* The column whose title is at the point, or -1. */
int32_t layout_column_at(const struct layout *l, int32_t x, int32_t y);

/* The button at the point, or -1. */
int32_t layout_button_at(const struct layout *l, int32_t x, int32_t y);

/* How many whole rows the list shows. */
int32_t layout_rows(const struct layout *l);

/* The row at the point with the list scrolled `scroll` rows down: 0 and up, maybe past the last; -1 outside the list. */
int32_t layout_row_at(const struct layout *l, int32_t x, int32_t y, int32_t scroll);

/* `scroll` kept so that a list of `rows` rows shows no more empty room than it must. */
int32_t layout_scroll(const struct layout *l, int32_t rows, int32_t scroll);

/* `scroll` moved as little as shows row `row`. */
int32_t layout_scroll_to(const struct layout *l, int32_t rows, int32_t scroll, int32_t row);

/* The sheet: in the middle of the list for a window of the full kind, the whole content of a small one. */
struct canvas_rect layout_sheet(const struct layout *l, bool small);

/* Button `which` of `count` (1 or 2) on the sheet, from the right: 0 is the rightmost. */
struct canvas_rect layout_sheet_button(struct canvas_rect sheet, int32_t which);

/* The sheet button at the point, among `count`, or -1. */
int32_t layout_sheet_button_at(struct canvas_rect sheet, int32_t count, int32_t x, int32_t y);

bool layout_inside(struct canvas_rect r, int32_t x, int32_t y);

#endif
