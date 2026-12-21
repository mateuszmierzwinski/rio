/* demo — displayd's own windows until programs can open theirs (E4.6): three
 * glass windows, one gliding on a figure-of-eight, one with live meters, one
 * with a player's card, and a different one raised every few seconds. It is
 * what the desktop is measured and looked at with. */
#ifndef DISPLAYD_DEMO_H
#define DISPLAYD_DEMO_H

#include "desktop.h"
#include "scene.h"

#define DEMO_WINDOWS 3u

#define DEMO_TYPED_MAX 48u

struct demo {
    uint32_t id[DEMO_WINDOWS];
    char typed[DEMO_WINDOWS][DEMO_TYPED_MAX + 1u]; /* what was typed into each, shown at its foot */
    const struct canvas_font *font;
    canvas_color accent[DEMO_WINDOWS];
    uint32_t top;        /* which demo window is on top */
    double raised_at;
    int32_t home_x, home_y; /* the gliding window's centre of motion */
};

/* 0, or -1 when a window could not be opened. The font titles the windows
 * (NULL: untitled). */
int demo_open(struct demo *d, struct scene *s, const struct canvas_font *font);

/* The scene at time t (seconds): the meters always; with `autopilot` also the
 * gliding window and the raising (without it, a person drives). True when the
 * order of the windows changed (the panel's buttons follow). */
bool demo_step(struct demo *d, struct scene *s, double t, bool autopilot);

/* A key (an X11 keysym) typed into window `focus`: printable ASCII is added,
 * BackSpace takes one away; anything else, and a window that is not the
 * demo's, is ignored. */
void demo_key(struct demo *d, struct scene *s, uint32_t focus, uint32_t keysym);

/* The panel's buttons for the demo's windows, the topmost one lit. */
void demo_panel_state(const struct demo *d, const struct scene *s, struct panel_state *st);

#endif
