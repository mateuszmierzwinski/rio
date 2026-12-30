/* picker: marking what to take on the frozen screen, with no screen: a
 * region dragged with the pointer, or the window under it. Space goes from
 * the one way to the other, Escape gives up. Pure.
 *
 * Marking a region: the button down, a drag, the button up takes what was
 * marked. A drag with no area takes nothing, and marking goes on. Picking
 * a window: the window under the pointer is marked, and letting the button
 * go takes it. */
#ifndef RIO_SHOT_PICKER_H
#define RIO_SHOT_PICKER_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "geom.h"

enum picker_outcome {
    PICKER_SAME = 0,  /* nothing to draw again */
    PICKER_CHANGED,   /* what is marked may have changed */
    PICKER_TAKEN,     /* picker_marked is what to save */
    PICKER_CANCELLED, /* nothing is saved */
};

struct picker {
    const struct canvas_rect *window; /* the screen's windows, the topmost first (winlist.h) */
    uint32_t windows;
    int32_t width, height; /* the screen's */
    bool by_window;        /* picking a window, not marking a region */
    bool dragging, was_down;
    struct geom_point from, at; /* where the drag began, and the pointer */
};

void picker_init(struct picker *p, bool by_window, const struct canvas_rect *window, uint32_t windows, int32_t width,
                 int32_t height);

/* The pointer at a place of the screen (one outside is taken as the nearest inside), its button down or not. */
enum picker_outcome picker_pointer(struct picker *p, int32_t x, int32_t y, bool down);

/* A key going down. */
enum picker_outcome picker_key(struct picker *p, uint32_t keysym);

/* What is marked now: the region dragged so far, or the window under the
 * pointer. No width when nothing is (no drag begun, or one with no area). */
struct canvas_rect picker_marked(const struct picker *p);

#endif
