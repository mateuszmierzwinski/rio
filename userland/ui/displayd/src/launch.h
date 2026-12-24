/* launch — what the desktop's icons and the panel's Menu start (plan E4.3,
 * Matt 2026-12-23: a desktop to click through, not a picture of one).
 *
 * Two fixed lists: the icons down the desktop's left side (a double click
 * starts one), and the Menu's rows (one click). An entry names a program by
 * its full path and its arguments; displayd starts it and forgets it, and
 * the program opens its own window like any other (it must be named in the
 * areas policy to be let in). Pure: the lists, where things are on the
 * screen, and the menu's picture. */
#ifndef DISPLAYD_LAUNCH_H
#define DISPLAYD_LAUNCH_H

#include <stdbool.h>
#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "effects.h"
#include "icons.h"
#include "text.h"

#define LAUNCH_ARGS_MAX 4u
#define MENU_WIDTH 230
#define MENU_ROW 44
#define MENU_PAD 8

struct launch_entry {
    enum icon icon;
    const char *label;
    const char *argv[LAUNCH_ARGS_MAX + 1u]; /* argv[0] a full path; NULL-ended; argv[0] NULL: nothing to start */
    bool hibernates; /* it asks the machine to hibernate: a refusal is worth telling (launch_refusal) */
};

#define LAUNCH_NOTICE 96u /* room for what launch_refusal writes */

/* What to tell the person when the machine would not hibernate, from
 * minikern's /proc/hibernate (its "result:" and "state:" lines) read a
 * moment after the tool was started: "Cannot hibernate: <the state>" into
 * out (room LAUNCH_NOTICE) and true. False when the last try succeeded, or
 * the text says nothing of one. */
bool launch_refusal(const char *proc_hibernate, char *out);

/* The desktop's icons, top to bottom, and the Menu's rows. */
const struct launch_entry *launch_desktop(uint32_t *count);
const struct launch_entry *launch_menu(uint32_t *count);

/* The icon of a window titled `title`: that of the Menu's entry whose name
 * the title begins with ("Terminal", "Files: /etc"), else the plain
 * program's. A title is a program's word: it picks a picture, nothing more. */
enum icon launch_icon_for(const char *title);

/* Where desktop icon `i` is on a screen `height` tall: the picture and its
 * name under it (desktop_icons draws by the same rule). */
struct canvas_rect launch_icon_box(int32_t height, uint32_t i);

/* The desktop icon at screen (x, y), or -1. */
int32_t launch_icon_at(int32_t height, int32_t x, int32_t y);

/* Where the menu opens: beside the panel, level with its Menu button, wholly
 * on the screen. */
struct canvas_rect launch_menu_place(struct canvas_rect tab_at, int32_t screen_height, uint32_t rows);

/* The mixer the panel's sound icon opens. */
const struct launch_entry *launch_mixer(void);

/* The machine's own actions (hibernate, restart, shut down): icons in a row
 * at the menu's foot, each with its name under it, not rows of it. */
const struct launch_entry *launch_power(uint32_t *count);

/* Which of them is at (x, y) in the menu's own coordinates, or -1. */
int32_t launch_menu_power_at(uint32_t rows, int32_t x, int32_t y);

/* The menu's row at (x, y) in the menu's own coordinates, or -1. */
int32_t launch_menu_row_at(uint32_t rows, int32_t x, int32_t y);

/* The menu drawn into its window's surface: light glass, a row an entry,
 * the row under the pointer (`lit`, -1: none) picked out; at its foot the
 * power icons, each named under it, the one under the pointer (`power_lit`,
 * -1: none) picked out. */
void launch_menu_draw(struct canvas *surface, const struct canvas_font *font, const struct launch_entry *e,
                      uint32_t rows, int32_t lit, int32_t power_lit);

#endif
