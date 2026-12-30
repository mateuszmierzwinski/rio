/* menubar — a window's menu bar under its title bar (Matt, 2026-12-29: "a
 * real top menu with File: New, Open, Save"; VLC's menu): a row of titles,
 * and under the one that is open a sheet of its items. The program keeps the
 * bar's state, draws it into its own window, and is told which item a press
 * chose. Pure: where things are, what a pointer does, and the picture. */
#ifndef RIO_CANVAS_MENUBAR_H
#define RIO_CANVAS_MENUBAR_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define MENUBAR_H 26      /* the bar's height */
#define MENUBAR_ROW 28    /* an item's height in a sheet */
#define MENUBAR_ITEMS 8u  /* items a menu may have */
#define MENUBAR_NOTHING (-1)

struct menubar_menu {
    const char *title;
    const char *item[MENUBAR_ITEMS];
    uint32_t items;
};

struct menubar {
    const struct menubar_menu *menu;
    uint32_t menus;
    int32_t x, top, width; /* where the bar lies in the window */
    int32_t open;          /* the menu whose sheet is down, or MENUBAR_NOTHING */
    int32_t lit;           /* the item under the pointer in that sheet, or MENUBAR_NOTHING */
};

/* The choice a press made: which menu and which of its items. */
#define MENUBAR_CHOICE(menu, item) ((int32_t)(menu) * 16 + (int32_t)(item))

/* Title `i`'s place on the bar, and the open menu's sheet under it (w 0 when none is open). */
struct canvas_rect menubar_title_box(const struct menubar *m, const struct canvas_font *font, uint32_t i);
struct canvas_rect menubar_sheet_box(const struct menubar *m, const struct canvas_font *font);

/* The pointer at (x, y), `pressed` when its button went down just now. A
 * press on a title opens its sheet (or closes it), the pointer over another
 * title while one is open opens that one, a press on an item closes the
 * sheet and is the answer (MENUBAR_CHOICE), a press anywhere else closes it.
 * `*changed`: the bar is to be drawn again. `*taken`: the press was the
 * bar's, and what lies under it must not act on it. */
int32_t menubar_pointer(struct menubar *m, const struct canvas_font *font, int32_t x, int32_t y, bool pressed,
                        bool *changed, bool *taken);

/* The bar, and the open sheet over whatever is under it. */
void menubar_draw(struct canvas *c, const struct canvas_font *font, const struct menubar *m);

#endif
