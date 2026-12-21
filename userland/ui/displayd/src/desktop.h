/* desktop — the wallpaper and the panel (plan E4.3).
 *
 * The wallpaper is made at an eighth of the screen's size (a gradient and
 * soft colour fields), blurred there and scaled up: smooth, and made in
 * milliseconds. A second, much blurrier copy is what Mica glass samples (the
 * panel's). No text yet: the panel's clock is a dial until a font is chosen. */
#ifndef DISPLAYD_DESKTOP_H
#define DISPLAYD_DESKTOP_H

#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define DESKTOP_PANEL_HEIGHT 48
#define DESKTOP_PANEL_MARGIN 10
#define DESKTOP_PANEL_BUTTONS_MAX 16u

/* Both canvases screen-sized, made here (free their px). 0, or -1 without memory. */
int desktop_wallpaper(int32_t width, int32_t height, struct canvas *wallpaper, struct canvas *blurred);

/* Where the panel goes on a screen of that size. */
struct canvas_rect desktop_panel_at(int32_t width, int32_t height);

struct panel_state {
    canvas_color button[DESKTOP_PANEL_BUTTONS_MAX]; /* the windows' accents, bottom first */
    uint32_t buttons;
    uint32_t active;   /* which button is the top window's */
    int32_t hour, minute;
    const struct canvas_font *font; /* the time beside the dial; NULL: the dial alone */
};

/* Which button of the panel is at screen (x, y): its index, or -1. */
int32_t desktop_panel_button_at(struct canvas_rect panel_at, const struct panel_state *st, int32_t x, int32_t y);

/* The panel drawn into `panel` (panel_at's size): Mica glass from `blurred`,
 * the launcher, a button a window, the clock. */
void desktop_panel(struct canvas *panel, const struct canvas *blurred, struct canvas_rect panel_at,
                   const struct panel_state *st);

#endif
