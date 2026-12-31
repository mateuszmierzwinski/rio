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
    ICON_FIREFOX, /* a program brought from elsewhere keeps its own icon (Matt, 2026-12-29): its picture when */
    ICON_VLC,     /* one was given (icon_use_picture), else the browser's and the player's marks drawn here */
    ICON_TRASH_FULL,    /* the trash with something in it */
    ICON_EXTERNAL,      /* a disk on a cable */
    ICON_REMOVABLE,     /* a flash stick */
    ICON_DOCUMENTS,     /* the documents folder: pages in it */
    ICON_APPLICATIONS,  /* the folder of programs */
    ICON_SYSTEM_FOLDER, /* a folder of the system's: a gear on it */
    ICON_COUNT
};

/* Icon `which` drawn over c in the square at (x, y), `size` pixels a side.
 * ICON_NONE and anything past the list draw nothing. */
void icon_draw(struct canvas *c, enum icon which, int32_t x, int32_t y, int32_t size);

/* From here on icon `which` is `picture`, scaled into its square (its
 * pixels stay the caller's, and must stay); NULL goes back to the drawn
 * mark. The pictures are the programs' own files, read where they are
 * installed: RIO's tree holds none of them. */
void icon_use_picture(enum icon which, const struct canvas *picture);

/* The icon a shortcut file names ("folder", "terminal", "media", ...: letters'
 * case aside), or ICON_APP for no name or one that is none of them; and the
 * name icon `which` goes by, "" for one a shortcut cannot name. */
enum icon icon_named(const char *name);
const char *icon_shortcut_name(enum icon which);

/* **The desktop's own icons are pictures** (Matt, 2026-12-28 and -29: the
 * glass style of his sheet, redrawn as RIO's own: userland/ui/icons/). This
 * reads them from `dir` (/usr/share/rio/icons on the board), each in up to
 * three sizes (`dir`/32, /64, /128, `<name>.png`), and from then on those
 * icons are drawn from the smallest picture that is large enough. An icon
 * whose file is not there keeps the mark drawn here. How many pictures were
 * read. */
#define ICON_PICTURES_DIR "/usr/share/rio/icons"
uint32_t icons_load(const char *dir);

#endif
