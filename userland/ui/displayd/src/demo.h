/* demo — displayd's own windows until programs can open theirs (E4.6): three
 * glass windows, one gliding on a figure-of-eight, one with live meters, one
 * with a player's card, and a different one raised every few seconds. It is
 * what the desktop is measured and looked at with. */
#ifndef DISPLAYD_DEMO_H
#define DISPLAYD_DEMO_H

#include "desktop.h"
#include "scene.h"

#define DEMO_WINDOWS 3u

struct demo {
    uint32_t id[DEMO_WINDOWS];
    canvas_color accent[DEMO_WINDOWS];
    uint32_t top;        /* which demo window is on top */
    double raised_at;
    int32_t home_x, home_y; /* the gliding window's centre of motion */
};

/* 0, or -1 when a window could not be opened. The font titles the windows
 * (NULL: untitled). */
int demo_open(struct demo *d, struct scene *s, const struct canvas_font *font);

/* The scene at time t (seconds): motion, meters, raising. True when the order
 * of the windows changed (the panel's buttons follow). */
bool demo_step(struct demo *d, struct scene *s, double t);

/* The panel's buttons for the demo's windows, bottom first. */
void demo_panel_state(const struct demo *d, struct panel_state *st);

#endif
