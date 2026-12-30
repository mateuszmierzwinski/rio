/* pick: the frozen screen shown over the whole screen, a little dimmed,
 * for marking what to take (picker.h says what the pointer and the keys
 * do). What is marked shows undimmed inside a thin line, a region with its
 * size in pixels beside it. */
#ifndef RIO_SHOT_PICK_H
#define RIO_SHOT_PICK_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"
#include "ui.h"

enum pick_result { PICK_TAKEN = 0, PICK_CANCELLED, PICK_FAILED };

struct pick_job {
    struct ui *ui;                    /* connected */
    const struct canvas *frozen;      /* the screen as it was read */
    const struct canvas_font *font;   /* for the words; NULL: none are drawn */
    const struct canvas_rect *window; /* the screen's windows, the topmost first */
    uint32_t windows;
    bool by_window; /* begins picking a window, not marking a region */
};

/* Opens the full-screen window and runs it until something is taken
 * (*taken is its rectangle in the frozen picture), Escape or the window's
 * close gives up, or the window cannot be had. The window is closed again. */
enum pick_result pick_run(const struct pick_job *job, struct canvas_rect *taken);

#endif
