/* chrome — a window's frame, drawn by the server (plan E4.3: server-side
 * decorations, so every window looks alike and a hung program can still be
 * moved), as concept/desktop_concept_art.jpeg draws it: a BeOS tab at the
 * window's top left holding the close box, the program's icon and its title,
 * its right edge flaring down into a body of light frosted glass. */
#ifndef DISPLAYD_CHROME_H
#define DISPLAYD_CHROME_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "effects.h"
#include "icons.h"
#include "scene.h"
#include "text.h"
#include "window_proto.h"

#define CHROME_TITLE_HEIGHT 24 /* the tab's height: a window's body starts below it */
#define CHROME_TAB_FLARE 24
#define CHROME_TAB_CORNER 10
#define CHROME_ZOOM_ROOM 18 /* what a zoom box adds to a tab's width: it stands by the close box */
#define CHROME_ZOOM_X 30    /* its left edge in the tab */

/* A program's small tabs, beside its window's own tab (plan E4.11). */
struct chrome_small_tab {
    bool shown, active;
    bool closable; /* while active it has a close box at its end (REQ_TAB's h) */
    uint32_t colour; /* 0x00RRGGBB, 0: the glass's own */
    char label[WINDOW_TAB_LABEL];
};

struct chrome_tabs {
    struct chrome_small_tab tab[WINDOW_TABS];
};

/* Which small tab (x, y), in the window's own coordinates, is on:
 * its index, WINDOW_TAB_NEW for the "+" box after them, or -1. `from` is
 * where the window's own tab ends and `most` where the strip must (the
 * window's width less the flare): a tab that does not fit is not there. */
int32_t chrome_small_tab_at(const struct canvas_font *font, const struct chrome_tabs *tabs, int32_t from,
                            int32_t most, int32_t x, int32_t y, bool *on_close);

/* The tab of a window `window_width` wide titled `title`: wide enough for the
 * close box, the icon and the title, never wider than the window allows. */
struct canvas_tab chrome_tab(const struct canvas_font *font, const char *title, int32_t window_width);

/* One of the server's own windows dressed: its surface drawn (the tab, the
 * frosted body) and the scene told its shape. */
void chrome_dress(struct scene *s, uint32_t id, enum icon icon, const struct canvas_font *font, const char *title);

/* A program's window: its frame layer drawn again (the tab over a clear body,
 * so the program's pixels show) and the scene told its shape; nothing for a
 * window with no frame layer. `zoomable`: a zoom box next to the close box,
 * for a window the server can resize (a Wayland toplevel). `tabs`: the
 * program's small tabs, drawn after the title in a tab grown to hold them
 * (NULL: none). */
void chrome_refresh(struct scene *s, uint32_t id, const struct canvas_font *font, const char *title, bool zoomable,
                    const struct chrome_tabs *tabs);

/* Where the small tabs of such a window begin: the end of its own tab's
 * contents. */
int32_t chrome_small_tabs_from(const struct canvas_font *font, const char *title, int32_t window_width, bool zoomable);

/* Whether (x, y), in a window's own coordinates, is on the zoom box of a tab
 * like `t`. */
bool chrome_on_zoom(const struct canvas_tab *t, int32_t x, int32_t y);

/* Whether (x, y), in a framed window's own coordinates, is on its close box,
 * at the tab's left. */
bool chrome_on_close(int32_t x, int32_t y);

/* The content area of a surface: below the tab, inside a margin. */
struct canvas_rect chrome_content(const struct canvas *surface);

#endif
