/* wm — what a pointer and keys do to the desktop (plan E4.4): a click raises
 * the window under it and gives it the keys, a drag of a title bar moves the
 * window, a click on a panel button raises that button's window. Pure: it
 * works on the scene and asks the caller where the panel's buttons are. */
#ifndef DISPLAYD_WM_H
#define DISPLAYD_WM_H

#include <stdbool.h>
#include <stdint.h>

#include "scene.h"

struct wm {
    int32_t x, y;           /* the pointer */
    uint32_t buttons;
    uint32_t focus;         /* the window keys go to; 0: none */
    uint32_t dragging;      /* the window being moved; 0: none */
    int32_t grab_x, grab_y; /* the pointer's place in the dragged window */
    /* The window a panel button at (x, y) stands for, or 0: the caller knows
     * where the panel draws them. */
    uint32_t (*panel_button_at)(void *ctx, int32_t x, int32_t y);
    void *ctx;
};

/* The topmost window at (x, y), or 0. */
uint32_t wm_window_at(const struct scene *s, int32_t x, int32_t y);

/* The pointer at (x, y) (clamped to the screen) with these buttons down. */
void wm_pointer(struct wm *w, struct scene *s, int32_t x, int32_t y, uint32_t buttons);

/* A program asks to move its window `id` (a title bar it draws itself): the
 * drag starts as a press on a tab would, from where the pointer is. Only
 * while the left button is held over that window, and no other drag runs:
 * a program cannot take the pointer on its own. Whether it started. */
bool wm_begin_drag(struct wm *w, const struct scene *s, uint32_t id);

#endif
