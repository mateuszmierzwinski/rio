/* icons — the desktop's pictures, drawn from shapes at any size (plan E4.3,
 * concept/desktop_concept_art.jpeg): the drives, folders and trash on the
 * desktop, and each program's mark in its tab and in the panel's taskbar.
 * Every icon is laid out on a 32 x 32 grid and scaled to the size asked, so
 * one drawing serves the 16-pixel tab and the 56-pixel desktop alike. */
#ifndef DISPLAYD_ICONS_H
#define DISPLAYD_ICONS_H

#include <stdint.h>

#include "canvas.h"

enum icon {
    ICON_NONE,
    ICON_FOLDER,
    ICON_DRIVE,
    ICON_DISKS,
    ICON_HOME,
    ICON_TRASH,
    ICON_TRACKER,
    ICON_MEDIA,
    ICON_TERMINAL,
    ICON_PREFERENCES,
    ICON_BROWSER,
    ICON_MAIL,
    ICON_TEXT,
    ICON_MONITOR,
    ICON_CALENDAR,
    ICON_APP, /* a program with no mark of its own */
    ICON_SLEEP,   /* hibernate: a moon; these three are flat marks in one grey, no tile */
    ICON_RESTART, /* an arrow going round */
    ICON_POWER,   /* shut down: the power mark */
    ICON_MEMORY,  /* a memory module: a board, its chips, its contacts */
    ICON_BLANK_DISK, /* a drive nothing can be read from: a drive with a question mark on an amber dot */
    ICON_COUNT
};

/* Icon `which` drawn over c in the square at (x, y), `size` pixels a side.
 * ICON_NONE and anything past the list draw nothing. */
void icon_draw(struct canvas *c, enum icon which, int32_t x, int32_t y, int32_t size);

#endif
