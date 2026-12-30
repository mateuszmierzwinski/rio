/* tool: rio-shot's own window. Under the menu bar a row to take the next
 * picture (of what, after how long, Take picture) and to keep this one
 * (Save, Save copy, Copy path, Discard); a row of markup tools, colours,
 * thicknesses, Undo and Redo; the picture as a sheet to draw on, scaled to
 * fit; and a line that says where the picture is, or that there is none.
 *
 * Taking a picture ends this program and starts it again as
 * `rio-shot -take <mode> -delay <n> -show`, so that the window is gone
 * from the screen before the picture and back after it. */
#ifndef RIO_SHOT_TOOL_H
#define RIO_SHOT_TOOL_H

#include "shotargs.h"
#include "take.h"
#include "text.h"
#include "ui.h"

struct tool_start {
    struct ui *ui;                  /* connected */
    const struct canvas_font *font;
    const char *self;               /* argv[0], for starting again */
    enum shot_mode mode;            /* the choices the window opens with */
    int32_t delay;
    struct take *taken;             /* the picture just taken, which the window takes over; NULL: none */
    const char *note;               /* said in its place when there is none; NULL: nothing was taken yet */
};

/* Opens the window and runs it until it is closed. 0, or 1 when the window could not be opened. */
int tool_run(const struct tool_start *start);

#endif
