/* window: the archive window: a menu bar, buttons, the archive's entries
 * as folders to walk, a foot line, and the sheet over them while work
 * runs. */
#ifndef RIO_ARCHIVE_WINDOW_H
#define RIO_ARCHIVE_WINDOW_H

#include "flow.h"
#include "text.h"
#include "ui.h"

struct window_start {
    struct ui *ui;
    const struct canvas_font *font;
    struct flow *flow;
    const char *open; /* the archive to open first (a path from the root), or NULL */
    const char *home; /* the folder the chooser starts in */
};

/* Opens the window and stays until it is closed. 0, or 1 when no window could be opened. */
int window_run(const struct window_start *start);

#endif
