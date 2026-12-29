/* ui_popup — the menu a right click opens (Matt, 2026-12-29: one right-click
 * menu across the desktop, Files and the tools).
 *
 * A short list where the press was, kept inside the window; a row may open a
 * second list beside it ("New file" > "Text file"). Pure like ui_menu: where
 * its parts stand, what a pointer does to it, and its picture. The program
 * opens it on a right press, gives it every pointer event while it is open,
 * and draws it last. */
#ifndef RIO_UI_POPUP_H
#define RIO_UI_POPUP_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define UI_POPUP_ROW 28
#define UI_POPUP_NONE (-1)

/* One row: its words, the number the program knows it by (not 0), whether it
 * can be chosen now, and the rows of the list it opens (NULL: it is chosen
 * itself). A NULL label is a line between groups. */
struct ui_popup_item {
    const char *label;
    uint32_t id;
    bool disabled;
    const struct ui_popup_item *sub;
    uint32_t subs;
};

struct ui_popup {
    const struct ui_popup_item *item;
    uint32_t items;
    const struct canvas_font *font; /* NULL: measured at a fixed width a character */
    bool open;
    int32_t x, y;         /* where the press was */
    int32_t win_w, win_h; /* the window it must stay in */
    int32_t top;          /* and the first row of the window it may cover */
    int32_t hot;          /* the row under the pointer, or UI_POPUP_NONE */
    int32_t sub_of;       /* the row whose list is open beside, or UI_POPUP_NONE */
    int32_t sub_hot;
    bool was_down;
};

struct ui_popup_result {
    bool taken;      /* the popup's: the program does nothing more with the event */
    bool changed;    /* its picture changed: draw the window, then the popup, again */
    uint32_t chosen; /* the row chosen, or 0 */
};

/* Opens the list at window point (x, y), inside a window `win_w` by `win_h`
 * whose content starts at row `top`. Nothing opens for no rows. */
void ui_popup_open(struct ui_popup *p, const struct canvas_font *font, const struct ui_popup_item *item, uint32_t items,
                   struct canvas_rect window, int32_t x, int32_t y);
void ui_popup_close(struct ui_popup *p);

/* A pointer event while it is open: moving marks the row under the pointer
 * and opens or shuts the second list; a press on a row that can be chosen
 * chooses it and shuts the popup; a press on a row with a list, a line or a
 * disabled row does nothing; a press anywhere else shuts it. */
struct ui_popup_result ui_popup_pointer(struct ui_popup *p, int32_t x, int32_t y, uint32_t buttons);

/* The lists' places, and their picture over whatever is under them. */
struct canvas_rect ui_popup_rect(const struct ui_popup *p);
struct canvas_rect ui_popup_sub_rect(const struct ui_popup *p);
void ui_popup_draw(const struct ui_popup *p, struct canvas *c);

#endif
