/* panel: where things stand in the tool's window, with no window: two rows
 * of choices and buttons under the menu bar, the sheet with the picture
 * under them, a line of words at the foot. Pure.
 *
 *   row 1: Whole screen | Region | Window    None | 3 s | 5 s | 10 s    Take picture    Save | Save copy | Copy path | Discard
 *   row 2: Pen | Marker | Arrow | Box | Text | Eraser    six colours    three thicknesses    Undo | Redo */
#ifndef RIO_SHOT_PANEL_H
#define RIO_SHOT_PANEL_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define PANEL_W 984
#define PANEL_H 640
#define PANEL_TOP 48 /* under the window's tab and the menu bar */

enum panel_group {
    PANEL_MODE = 0, /* what is taken: 3 */
    PANEL_DELAY,    /* after how long: 4 */
    PANEL_TAKE,     /* 1 */
    PANEL_FILE,     /* Save, Save copy, Copy path, Discard */
    PANEL_TOOL,     /* 6 */
    PANEL_COLOUR,   /* 6 */
    PANEL_SIZE,     /* 3 */
    PANEL_HISTORY,  /* Undo, Redo */
    PANEL_GROUPS,
};

enum { PANEL_SAVE = 0, PANEL_SAVE_COPY, PANEL_COPY_PATH, PANEL_DISCARD };
enum { PANEL_UNDO = 0, PANEL_REDO };

struct panel_control {
    enum panel_group group;
    uint32_t index;
};

/* How many controls a group has; 0 for what is no group. */
uint32_t panel_count(enum panel_group group);

/* Where a control stands; no width for one there is none of. */
struct canvas_rect panel_box(enum panel_group group, uint32_t index);

/* A control's words, or NULL: a colour and a thickness have none, nor has what is no control. */
const char *panel_label(enum panel_group group, uint32_t index);

/* The control at a place of the window. False, with *hit left alone, when there is none. */
bool panel_at(int32_t x, int32_t y, struct panel_control *hit);

/* The seconds of a delay choice: 0, 3, 5, 10; 0 for a number past them. */
int32_t panel_delay_seconds(uint32_t index);

/* The delay choice of so many seconds; the first (none) when there is no such choice. */
uint32_t panel_delay_choice(int32_t seconds);

/* Where the picture goes, and the line of words under it. */
struct canvas_rect panel_sheet(void);
struct canvas_rect panel_status(void);

#endif
