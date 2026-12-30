/* layout — where rio-vlc's parts stand in its window (plan E4.27). The
 * window is either the film's (its picture's size with the menu bar above,
 * the control bar below and the window's glass at the sides), or whatever
 * the desktop made it (maximized, full screen): then the picture is the
 * largest of the film's proportions that fits, in the middle. In full screen
 * the picture has the whole window and the bar lies over its bottom rows.
 * Pure. */
#ifndef RIO_VLC_LAYOUT_H
#define RIO_VLC_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define LAYOUT_MARGIN 12       /* the window's glass left and right of the picture: every window's content keeps off its borders */
#define LAYOUT_PICTURE_TOP 28  /* the picture lies under the menu bar (ui_menu's 24 rows and 4 of glass) */
#define LAYOUT_LEAST_W 480     /* the narrowest room for a picture: the menu bar's titles and the bar's parts need it */

struct layout {
    struct canvas_rect picture; /* where the film is drawn, in the window's content */
    int32_t bar_top;            /* the control bar's first row */
    bool chrome;                /* the menu bar and the bar are the window's own parts (not full screen) */
};

/* The content (w, h) a window has for a film whose picture is `film` (w, h). */
struct canvas_rect layout_content(struct canvas_rect film);

/* The parts of a content `content_w` by `content_h` showing a film of `film`'s proportions. */
struct layout layout_of(int32_t content_w, int32_t content_h, struct canvas_rect film, bool full_screen);

/* Where a panel `panel_w` by `panel_h` (the equalizer, the picture's adjustments) stands: in the middle of what
 * is above the bar, never left of or above the content. */
struct canvas_rect layout_panel(int32_t content_w, const struct layout *l, int32_t panel_w, int32_t panel_h);

#endif
