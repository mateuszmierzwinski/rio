/* ui_menu — a window's menu (plan E4.11): a bar of titles under the window's
 * tab, each opening a list of items drawn in the window itself, over its
 * content. The program gives the titles and items, draws the menu after its
 * own content, and hands it every pointer event first: the menu says whether
 * the event was its own, whether it must be drawn again, and which item was
 * chosen.
 *
 * Pure but for the drawing: its geometry comes from the font alone (a fixed
 * width a character without one), so it is tested on the host. */
#ifndef RIO_UI_MENU_H
#define RIO_UI_MENU_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define UI_MENU_HEIGHT 24 /* the bar's rows */
#define UI_MENU_NONE (-1)

/* One item: its words, the number the program knows it by (not 0), and
 * whether it carries a mark (a choice that is on). A NULL label is a line
 * between groups. */
struct ui_menu_item {
    const char *label;
    uint32_t id;
    bool checked;
};

struct ui_menu_title {
    const char *label;
    struct ui_menu_item *item;
    uint32_t items;
};

struct ui_menu {
    struct ui_menu_title *title;
    uint32_t titles;
    const struct canvas_font *font; /* NULL: measured at a fixed width a character */
    int32_t top;     /* the bar's first row in the window */
    int32_t open;    /* the title whose list shows, or UI_MENU_NONE */
    int32_t hot;     /* the item under the pointer there, or UI_MENU_NONE */
    bool was_down;   /* the button at the last event: a press is its going down */
};

/* What a pointer event was to the menu. */
struct ui_menu_result {
    bool taken;      /* the menu's: the program does nothing more with it */
    bool changed;    /* what the menu shows changed: draw the window's content, then the menu, again */
    uint32_t chosen; /* the item chosen, or 0 */
};

void ui_menu_init(struct ui_menu *m, const struct canvas_font *font, int32_t top, struct ui_menu_title *title,
                  uint32_t titles);

/* The bar, and the open list over whatever is under it. */
void ui_menu_draw(const struct ui_menu *m, struct canvas *c);

/* A pointer event at (x, y) in the window with these buttons. A press on a
 * title opens its list (or shuts it); with a list open every event is the
 * menu's: moving marks the item under the pointer or opens the title under
 * it, a press on an item chooses it, a press anywhere else shuts the list. */
struct ui_menu_result ui_menu_pointer(struct ui_menu *m, int32_t x, int32_t y, uint32_t buttons);

bool ui_menu_is_open(const struct ui_menu *m);
void ui_menu_close(struct ui_menu *m);

/* Where title `index` stands in the bar, and where its list would. */
struct canvas_rect ui_menu_title_rect(const struct ui_menu *m, uint32_t index);
struct canvas_rect ui_menu_list_rect(const struct ui_menu *m, uint32_t index);

#endif
