/* menu — the desktop's Menu (Matt, 2026-12-27: submenus "Accessories",
 * "Graphics" and "System", a search field, and a look between Windows 2000's
 * start menu and a modern flat one with a gloss).
 *
 * One sheet: a glossy band down its left side, a search field at its top,
 * the programs it shows itself, the three submenus (a row each, with an
 * arrow: the submenu opens beside it as a second sheet), and the power icons
 * at its foot. Typing while it is open fills the search field: the rows are
 * then the programs whose names hold what was typed, from every list.
 *
 * Pure: the state, where things are, what a pointer or a key does to it,
 * and the pictures. displayd owns the two windows and starts the programs. */
#ifndef DISPLAYD_MENU_H
#define DISPLAYD_MENU_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "launch.h"
#include "text.h"

#define MENU_WIDTH 264
#define MENU_SUB_WIDTH 220
#define MENU_SEARCH_MAX 32u
#define MENU_ROWS_MAX (LAUNCH_OWN_ROWS + LAUNCH_SUBMENUS)

struct menu {
    char search[MENU_SEARCH_MAX]; /* what was typed; empty: the Menu's own rows and the submenus */
    int32_t lit;       /* the row picked out, or -1 */
    int32_t power_lit; /* the power icon picked out, or -1 */
    int32_t open;      /* the launch_category whose submenu is open, or -1 */
    int32_t sub_lit;   /* the open submenu's row picked out, or -1 */
};

/* A row of the sheet: a program, or a submenu (`entry` NULL, `category` set). */
struct menu_row {
    const struct launch_entry *entry;
    int32_t category;
    const char *label;
    enum icon icon;
};

enum menu_key_result {
    MENU_KEY_NOT_OURS, /* the key is somebody else's */
    MENU_KEY_SPENT,    /* taken, nothing to draw */
    MENU_KEY_CHANGED,  /* the pictures changed */
    MENU_KEY_CLOSE,    /* the Menu closes */
    MENU_KEY_START,    /* menu_chosen() is started and the Menu closes */
};

/* A Menu just opened: nothing typed, nothing picked out, no submenu. */
void menu_reset(struct menu *m);

/* The sheet's rows as it stands, at most `room` (MENU_ROWS_MAX is enough). */
uint32_t menu_rows(const struct menu *m, struct menu_row *out, uint32_t room);

/* Where the sheet opens: under the Menu button, wholly on the screen. */
struct canvas_rect menu_place(const struct menu *m, struct canvas_rect tab_at, int32_t screen_height);

/* Where the open submenu's sheet opens beside `menu_at`, wholly on the
 * screen; a width of 0 when none is open. */
struct canvas_rect menu_sub_place(const struct menu *m, struct canvas_rect menu_at, int32_t screen_height);

/* The pointer at (x, y) of the sheet: the row or power icon there is picked
 * out, a submenu's row opens it, a program's row closes the open one. True
 * when anything changed. */
bool menu_point(struct menu *m, int32_t x, int32_t y);

/* The pointer at (x, y) of the open submenu's sheet. */
bool menu_point_sub(struct menu *m, int32_t x, int32_t y);

/* The pointer is over neither sheet: nothing is picked out but the open submenu's row. */
bool menu_point_away(struct menu *m);

/* A press where the pointer is (after menu_point or menu_point_sub): the
 * program to start, or NULL when the press starts nothing (the search
 * field, a submenu's row, the band). */
const struct launch_entry *menu_pressed(const struct menu *m, bool on_sub);

/* A key went down while the Menu is open: letters fill the search field,
 * Backspace takes one back, Escape empties the field and then closes, Up and
 * Down move, Right or Return opens a submenu, Left closes it, Return starts
 * what is picked out (or the first found). */
enum menu_key_result menu_key(struct menu *m, uint32_t keysym);

/* What Return or a press starts as the Menu stands, or NULL. */
const struct launch_entry *menu_chosen(const struct menu *m);

/* The sheets' pictures. */
void menu_draw(struct canvas *surface, const struct canvas_font *font, const struct menu *m);
void menu_sub_draw(struct canvas *surface, const struct canvas_font *font, const struct menu *m);

/* ── a desktop icon's right-click menu (Matt, 2026-12-29) ──────────────────
 * A small sheet of rows (launch_icon_menu) where the press was. */
#define MENU_ICON_WIDTH 200

/* Where a sheet of `rows` rows opens for a press at screen (x, y): there,
 * wholly on a screen `screen_w` by `screen_h`. */
struct canvas_rect menu_icon_place(uint32_t rows, int32_t x, int32_t y, int32_t screen_w, int32_t screen_h);

/* The row at (x, y) of such a sheet, or -1. */
int32_t menu_icon_row_at(uint32_t rows, int32_t x, int32_t y);

/* Its picture, row `lit` picked out (-1: none). */
void menu_icon_draw(struct canvas *surface, const struct canvas_font *font, const struct launch_entry *rows,
                    uint32_t count, int32_t lit);

#endif
