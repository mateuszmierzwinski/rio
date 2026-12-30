/* paint — the editor's picture: the text as the view laid it out, in the
 * styles' fonts and inks, with the line numbers, the caret's line, the
 * selection, a matched pair of brackets and the caret; the scroll bar; the
 * find bar; the status line; the sheets with their questions. And where
 * those parts stand in a window of a given size.
 *
 * The text is drawn on a canvas made over its own rectangle of the window,
 * so nothing of it can reach the menu bar above, the line numbers at its
 * left or the status line below; the window library says such a canvas's
 * drawing as part of the window's (ui_draw_begin). */
#ifndef RIO_EDIT_PAINT_H
#define RIO_EDIT_PAINT_H

#include <stdint.h>

#include "canvas.h"
#include "editor.h"
#include "faces.h"
#include "field.h"
#include "findbar.h"
#include "scrollbar.h"
#include "view.h"

#define PAINT_GUTTER 12   /* left of the page, right of the line numbers: a quote's bar stands there */
#define PAINT_SCROLL_W 12 /* the scroll bar's width */
#define PAINT_STATUS_H 26 /* the status line's height */
#define PAINT_NO_BRACKET UINT32_MAX

struct paint_layout {
    struct canvas_rect text;   /* the text's rectangle: the line numbers, then PAINT_GUTTER, then the page */
    struct canvas_rect bar;    /* the scroll bar's track */
    struct canvas_rect panel;  /* the find bar, of no height when it is shut */
    struct canvas_rect status; /* the status line */
    int32_t numbers;           /* how wide the line numbers' column is, 0 for none */
};

struct paint_scene {
    struct canvas *window;
    struct faces *faces;
    struct view *view;
    const struct editor *editor;
    int32_t scroll;      /* the page row at the top of the text's rectangle */
    int32_t sideways;    /* how far the page is scrolled to the left: only when lines are not wrapped */
    int32_t numbers;     /* the line numbers' column's width, 0 when they are not shown */
    int32_t panel;       /* the find bar's height, 0 when it is shut */
    uint32_t bracket[2]; /* a matched pair to mark, both PAINT_NO_BRACKET for none */
};

/* The find bar as it shows. */
struct paint_find {
    const struct field *find, *replacement;
    enum findbar_part focus; /* the box the caret is in, or FINDBAR_NOTHING while it is in the text */
    bool replacing, match_case;
    const char *count; /* "3 of 17", or what else there is to say of the search */
};

/* Where the parts stand in a window `width` by `height` with line numbers
 * `numbers` wide and a find bar `panel` high; how wide its page is, and
 * where the page's left edge is in the window. */
struct paint_layout paint_layout(int32_t width, int32_t height, int32_t numbers, int32_t panel);
float paint_page_width(const struct paint_layout *l);
int32_t paint_page_x(const struct paint_layout *l);

/* The scroll bar as numbers, for the scene as it is. */
struct scrollbar paint_scrollbar_of(const struct paint_scene *s);

/* The page's rows from `from` up to `to`, where they show: cleared and
 * drawn again, with all that belongs to them. The ends must lie between
 * rows of text (or outside what shows). */
void paint_text(const struct paint_scene *s, int32_t from, int32_t to);

void paint_scrollbar(const struct paint_scene *s);

/* The status line: `facts` at its left, `note` (what the editor has to say just now) at its right. */
void paint_status(const struct paint_scene *s, const char *facts, const char *note);

/* The find bar in its panel: nothing when the panel has no height. */
void paint_findbar(const struct paint_scene *s, const struct paint_find *find);

/* The window's content dimmed and the sheet over it: its question, a line under it, the three answers. */
void paint_sheet(const struct paint_scene *s, const char *question, const char *detail);

/* The same card asking for a line number: a title, the box being typed in, a line under it. */
void paint_goto(const struct paint_scene *s, const struct field *number, const char *detail);

#endif
