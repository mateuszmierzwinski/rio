/* paint — the editor's picture: the text as the view laid it out, in the
 * styles' fonts and inks, with the selection and the caret; the scroll bar;
 * the status line; the sheet with its question. And where those parts
 * stand in a window of a given size.
 *
 * The text is drawn on a canvas made over its own rectangle of the window,
 * so nothing of it can reach the menu bar above or the status line below;
 * the window library says such a canvas's drawing as part of the window's
 * (ui_draw_begin). */
#ifndef RIO_EDIT_PAINT_H
#define RIO_EDIT_PAINT_H

#include <stdint.h>

#include "canvas.h"
#include "editor.h"
#include "faces.h"
#include "scrollbar.h"
#include "view.h"

#define PAINT_GUTTER 12   /* left of the page, inside the text's rectangle: a quote's bar stands there */
#define PAINT_SCROLL_W 12 /* the scroll bar's width */
#define PAINT_STATUS_H 26 /* the status line's height */

struct paint_layout {
    struct canvas_rect text;   /* the text's rectangle; the page begins PAINT_GUTTER inside it */
    struct canvas_rect bar;    /* the scroll bar's track */
    struct canvas_rect status; /* the status line */
};

struct paint_scene {
    struct canvas *window;
    struct faces *faces;
    struct view *view;
    const struct editor *editor;
    int32_t scroll; /* the page row at the top of the text's rectangle */
};

/* Where the parts stand in a window `width` by `height`, and how wide its page is. */
struct paint_layout paint_layout(int32_t width, int32_t height);
float paint_page_width(const struct paint_layout *l);

/* The scroll bar as numbers, for the scene as it is. */
struct scrollbar paint_scrollbar_of(const struct paint_scene *s);

/* The page's rows from `from` up to `to`, where they show: cleared and
 * drawn again, the selection and the caret with them. The ends must lie
 * between rows of text (or outside what shows). */
void paint_text(const struct paint_scene *s, int32_t from, int32_t to);

void paint_scrollbar(const struct paint_scene *s);

/* The status line: `facts` at its left, `note` (what the editor has to say just now) at its right. */
void paint_status(const struct paint_scene *s, const char *facts, const char *note);

/* The window's content dimmed and the sheet over it: its question, a line under it, the three answers. */
void paint_sheet(const struct paint_scene *s, const char *question, const char *detail);

#endif
