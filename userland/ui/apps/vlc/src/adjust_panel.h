/* adjust_panel — Video > Adjust... (plan E4.27): three lying sliders for the
 * picture's brightness, contrast and saturation, a Reset button and a close
 * box, on a plate over the picture. Where its parts stand, what a pointer
 * does to it, and its picture; the colours' arithmetic is adjust.c's. Pure. */
#ifndef RIO_VLC_ADJUST_PANEL_H
#define RIO_VLC_ADJUST_PANEL_H

#include "adjust.h"
#include "panel.h"

#define ADJUST_PANEL_W 340
#define ADJUST_PANEL_H 156

enum adjust_part { ADJUST_NOTHING, ADJUST_CLOSE, ADJUST_RESET, ADJUST_SLIDER };

struct adjust_panel {
    bool open;
    struct canvas_rect at; /* where the program put it: ADJUST_PANEL_W by ADJUST_PANEL_H */
    int32_t held;          /* the slider being dragged (an adjust_which), or PANEL_NOT_HELD */
};

/* What is at (x, y); for ADJUST_SLIDER `which` says which one. */
enum adjust_part adjust_panel_at(const struct adjust_panel *p, int32_t x, int32_t y, int32_t *which);

/* A pointer event at (x, y): `pressed` when the button went down with this event, `held` while it is down. A
 * press on a slider, and a drag from there to anywhere, sets its value; Reset makes all three 0; the close box
 * shuts the panel. Everything inside the panel is the panel's. A panel that is not open takes nothing. */
struct panel_result adjust_panel_pointer(struct adjust_panel *p, struct adjust *values, int32_t x, int32_t y, bool pressed,
                                         bool held);

void adjust_panel_draw(struct canvas *to, const struct canvas_font *font, const struct adjust_panel *p,
                       const struct adjust *values);

#endif
