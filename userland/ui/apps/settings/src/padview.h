/* padview — the Xbox controller's layout as a picture's parts (plan K10.13;
 * Matt, 2026-12-30: "list there found pads plus their layout and on key
 * press glow the layout button"). Where each button, stick and trigger sits
 * in a box PADVIEW_W wide and PADVIEW_H high, and what a pad's state makes
 * of each: lit or not, how far a trigger is pulled, where a stick's knob
 * is. Pure; the Settings program draws it. */
#ifndef RIO_SETTINGS_PADVIEW_H
#define RIO_SETTINGS_PADVIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "pads.h"

#define PADVIEW_W 420
#define PADVIEW_H 240
#define PADVIEW_BODY_Y 48 /* the pad's body: under the bumpers and triggers */

enum padview_kind {
    PADVIEW_BUTTON,  /* round or a bar: lit while pressed */
    PADVIEW_TRIGGER, /* a bar that fills as it is pulled */
    PADVIEW_STICK,   /* a well with a knob that moves; lit while pressed in */
};

struct padview_part {
    enum padview_kind kind;
    int16_t x, y, w, h;  /* in the picture's box */
    uint16_t button;     /* BUTTON, STICK: the bit that lights it */
    bool right;          /* TRIGGER, STICK: the right one */
    const char *label;   /* what is written on it; NULL: nothing */
};

/* The parts, back to front, and how many. */
const struct padview_part *padview_parts(uint32_t *count);

/* Whether the part glows for this state: its button held, its trigger
 * pulled at all, its stick pressed in. */
bool padview_lit(const struct padview_part *p, const struct pad_state *s);

/* How far a trigger part is pulled: 0..100. 0 for any other part. */
int32_t padview_pull(const struct padview_part *p, const struct pad_state *s);

/* A stick part's knob: how far from the well's middle, in pixels, for a
 * knob that may travel `reach` each way (up on the pad is up on the
 * screen). Nothing for any other part. */
void padview_knob(const struct padview_part *p, const struct pad_state *s, int32_t reach, int32_t *dx, int32_t *dy);

#endif
