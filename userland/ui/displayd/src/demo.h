/* demo — displayd's own windows until programs open theirs (plan E4.3, E4.6):
 * the four of concept/desktop_concept_art.jpeg, Files, Media, Terminal and
 * Preferences, with the player's waveform moving and, unattended, a window
 * gliding and a different one raised every few seconds. It is what the
 * desktop is measured and looked at with. */
#ifndef DISPLAYD_DEMO_H
#define DISPLAYD_DEMO_H

#include "desktop.h"
#include "scene.h"

#define DEMO_WINDOWS 4u

#define DEMO_TYPED_MAX 48u

struct demo {
    uint32_t id[DEMO_WINDOWS];
    char typed[DEMO_WINDOWS][DEMO_TYPED_MAX + 1u]; /* what was typed: the terminal's line */
    const struct canvas_font *font;
    uint32_t top;           /* which demo window is on top */
    double raised_at;
    int32_t home_x, home_y; /* the gliding window's centre of motion */
};

/* 0, or -1 when a window could not be opened. The font writes the windows'
 * words (NULL: none). */
int demo_open(struct demo *d, struct scene *s, const struct canvas_font *font);

/* The scene at time t (seconds): the waveform always; with `autopilot` also
 * the gliding window and the raising (without it, a person drives). True when
 * the order of the windows changed (the panel's taskbar follows). */
bool demo_step(struct demo *d, struct scene *s, double t, bool autopilot);

/* A key (an X11 keysym) typed into window `focus`: the terminal takes
 * printable ASCII and BackSpace; anything else is ignored. */
void demo_key(struct demo *d, struct scene *s, uint32_t focus, uint32_t keysym);

/* The panel's taskbar rows for the demo's windows added (panel_add_task),
 * the topmost one lit. */
void demo_tasks(const struct demo *d, const struct scene *s, struct panel_state *st);

#endif
