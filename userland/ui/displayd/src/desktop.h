/* desktop — the wallpaper, the desktop's icons and the panel (plan E4.3), as
 * concept/desktop_concept_art.jpeg draws them: a frosty wallpaper; the drives,
 * home and trash down the left; and on the right a tall panel of light glass,
 * BeOS's Deskbar in spirit: the time and date, the state of the machine, a
 * Menu button and a taskbar listing the running programs.
 *
 * The wallpaper is made at an eighth of the screen's size (a gradient and soft
 * fields), blurred there and scaled up, then dusted with frost at full size. A
 * second, much blurrier copy is what the panel's glass samples. */
#ifndef DISPLAYD_DESKTOP_H
#define DISPLAYD_DESKTOP_H

#include <stdbool.h>
#include <stdint.h>

#include "btsheet.h"
#include "wifisheet.h"
#include "canvas.h"
#include "icons.h"
#include "text.h"

#define PANEL_TASKS_MAX 12u
#define DESKTOP_WINDOW_VEIL 0xb9b9b9b9u /* windows' frosting: white at 185, premultiplied */
#define PANEL_METERS 4u
#define PANEL_METER_BARS 8u
#define PANEL_STATUS_TEXT 48u

enum panel_mark { PANEL_MARK_NONE, PANEL_MARK_DOT, PANEL_MARK_PAUSE };

/* One row of the taskbar: a running program's window. The strings are the
 * caller's and must outlive the drawing. */
struct panel_task {
    uint32_t window;
    enum icon icon;
    const char *name;
    const char *note; /* what it shows, under the name; NULL: nothing */
    uint8_t mark;     /* enum panel_mark, at the row's end */
};

/* One of the machine's meters: a short history, newest last, 0..100. */
struct panel_meter {
    const char *label;
    uint8_t bar[PANEL_METER_BARS];
};

struct panel_state {
    struct panel_task task[PANEL_TASKS_MAX];
    uint32_t tasks;
    uint32_t active; /* the topmost window's row; PANEL_TASKS_MAX: none */
    struct panel_meter meter[PANEL_METERS];
    int32_t hour, minute;
    bool clock12; /* "10:42 PM" rather than "22:42" */
    char date[32]; /* "Thu Dec 17, 2026" */
    bool net_up, sound_on;    /* the status icons at the foot: dimmed when not */
    char net_text[PANEL_STATUS_TEXT], sound_text[PANEL_STATUS_TEXT]; /* what their tips say */
    bool bt_there, bt_on;     /* a Bluetooth controller is there (its icon is drawn only then); its radio is in use */
    char bt_text[PANEL_STATUS_TEXT];
    bool wifi_there, wifi_on; /* a Wi-Fi card is there (its icon is drawn); a network is joined */
    struct wifistat wifi;     /* what the Wi-Fi service last said, whole: for the sheet its icon opens */
    char wifi_text[PANEL_STATUS_TEXT];
    struct btstatus bt;  /* what the Bluetooth service last said, whole: for the sheet its icon opens */
    const struct canvas_font *font; /* NULL: no words */
};

/* The taskbar's windows as the lines of WINDOW_LIST_PATH (window_proto.h):
 * "<number> <pid> <title>" each, the pid from `pid_of` (0: not known). How
 * many bytes were written, the text always ended. */
uint32_t panel_windows_text(const struct panel_state *st, uint32_t (*pid_of)(uint32_t window), char *out, uint32_t room);

/* A row added to the taskbar for window `window` (nothing when it is full);
 * it is the lit row when the window is `top`, the topmost one. */
void panel_add_task(struct panel_state *st, uint32_t window, enum icon icon, const char *name, const char *note,
                    uint8_t mark, uint32_t top);

/* The desktop's icons and their names drawn onto the wallpaper, each where
 * the grid has it (launch_icon_box; font NULL: the icons alone). The
 * wallpaper as it is before them is kept for desktop_icons_changed. */
void desktop_icons(struct canvas *wallpaper, const struct canvas_font *font);

/* All of them drawn again after they changed or moved (a disk came, a file
 * was made on the desktop, an icon was dragged): the wallpaper as it was
 * before them put back, then the icons and the Menu's tab. The whole
 * screen is to be shown anew after it. */
void desktop_icons_changed(struct canvas *wallpaper, const struct canvas_font *font);

/* Which icon is picked out (-1: none): drawn on a plate at the next
 * desktop_icons or desktop_icons_changed. */
void desktop_icon_selected(int32_t icon);


/* The Menu's tab drawn onto the wallpaper, a bubble out of the screen's top
 * left corner (Matt, 2026-12-23: not a button as wide as the panel). */
void desktop_menu_tab(struct canvas *wallpaper, const struct canvas_font *font);

/* Where that tab is on the screen. */
struct canvas_rect desktop_menu_tab_at(void);

/* Whether screen (x, y) is on the Menu's tab. */
bool desktop_on_menu_button(int32_t x, int32_t y);

/* **The panel is a tab in the screen's top right corner** (Matt, 2026-12-30:
 * "taskbar move to top-right corner so it looks like a tab, starting with
 * screen edges and grows with amount of windows being opened. Only bottom
 * left corner is rounded this way"). This is the most it takes on a screen
 * of that size: against the top and right edges, the screen's height. */
struct canvas_rect desktop_panel_at(int32_t width, int32_t height);

/* How tall it is with `tasks` windows listed: the clock, the meters, a row a
 * window and the status icons under them; never more than `most`. */
int32_t desktop_panel_height(uint32_t tasks, int32_t most);

/* The panel's status icons, left to right. */
enum panel_status { PANEL_STATUS_NONE = -1, PANEL_STATUS_NETWORK, PANEL_STATUS_SOUND, PANEL_STATUS_BLUETOOTH, PANEL_STATUS_WIFI };

/* Where a small sheet of w x h opened from the panel's foot goes: under the
 * panel, its right edge with the panel's, kept on `screen` (a panel that
 * reaches the screen's foot has the sheet over its last rows). The volume
 * sheet's and the Bluetooth sheet's place. */
struct canvas_rect desktop_foot_sheet_place(struct canvas_rect panel_at, struct canvas_rect screen, int32_t w, int32_t h);

/* Which status icon screen (x, y) is on. */
enum panel_status desktop_panel_status_at(struct canvas_rect panel_at, int32_t x, int32_t y);

/* A status icon's tip: where its window goes (left of the panel, level with
 * the icons, so the panel never covers it; inside the screen's width) for
 * words `text_width` pixels wide, and its picture. */
struct canvas_rect desktop_tip_place(struct canvas_rect panel_at, enum panel_status which, int32_t text_width,
                                     int32_t screen_width);
void desktop_tip_draw(struct canvas *surface, const struct canvas_font *font, const char *text);

/* How wide the tip's words are in its letters (0 without a font). */
int32_t desktop_tip_text_width(const struct canvas_font *font, const char *text);

/* The window whose taskbar row's close mark (the row's right end) is at
 * screen (x, y), or 0: a way to close a window whatever its title bar does. */
uint32_t desktop_panel_close_at(struct canvas_rect panel_at, const struct panel_state *st, int32_t x, int32_t y);

/* The window of the taskbar row at screen (x, y), or 0 when none is there. */
uint32_t desktop_panel_window_at(struct canvas_rect panel_at, const struct panel_state *st, int32_t x, int32_t y);

/* The panel drawn into `panel` (panel_at's size): glass from `blurred`, then
 * everything panel_state says. */
void desktop_panel(struct canvas *panel, const struct canvas *blurred, struct canvas_rect panel_at,
                   const struct panel_state *st);

/* The panel's two halves, for a composer that keeps them apart (the glass a
 * picture that changes with the wallpaper and the look, the content a list
 * said anew at every change): `desktop_panel` is the one, then the other.
 * The content is fills, rounded rectangles, triangles and words only. */
void desktop_panel_glass(struct canvas *panel, const struct canvas *blurred, struct canvas_rect panel_at);
void desktop_panel_content(struct canvas *panel, const struct panel_state *st);

/* Which of the panel's meters screen (x, y) is on, left to right from 0 (the
 * order sysmeter gives them: CPU, RAM, Net, Temp); -1: none. */
int32_t desktop_panel_meter_at(struct canvas_rect panel_at, int32_t x, int32_t y);

/* Where the meters' strip is in the panel. */
struct canvas_rect desktop_panel_meters_at(const struct canvas *panel);

/* Only the meters' strip of the panel drawn again (its glass, then the four
 * meters), and where that strip is in the panel: what changes every second,
 * a twelfth of the panel, while the rest stands. The same pixels as
 * `desktop_panel` puts there. */
struct canvas_rect desktop_panel_meters(struct canvas *panel, const struct canvas *blurred, struct canvas_rect panel_at,
                                        const struct panel_state *st);

#endif
