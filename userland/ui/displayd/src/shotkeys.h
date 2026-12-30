/* shotkeys — the desktop's part in taking pictures of the screen (plan E5.16;
 * Matt, 2026-12-30: "Set mac-like keys for it. Print screen button brings
 * app (starts it)."): which keys start the screenshot tool and how, and the
 * list of windows the tool asks for so that it can offer one to pick. */
#ifndef RIO_DISPLAYD_SHOTKEYS_H
#define RIO_DISPLAYD_SHOTKEYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "launch.h"
#include "scene.h"

#define SHOT_TOOL "/usr/bin/rio-shot"
#define SHOT_WINDOWS_PATH "/run/displayd.shot-windows" /* not WINDOW_LIST_PATH: that is the taskbar's list */
#define SHOT_KEY_PRINT 0xff61u /* Print Screen */

enum shot_action {
    SHOT_NOTHING = 0,
    SHOT_OPEN,   /* the tool's window */
    SHOT_SCREEN, /* the whole screen, at once */
    SHOT_REGION, /* a region marked by hand (Space there picks a window instead) */
};

/* What a key asks of the screenshot tool. As on a Mac, with the Windows key
 * for Command: Windows+Shift+3 the whole screen, Windows+Shift+4 a region,
 * Windows+Shift+5 the tool. The digits count as themselves and as what
 * Shift makes of them on the US layout (# $ %), since keyboards differ in
 * which they send. Print Screen alone opens the tool. */
enum shot_action shotkeys_action(uint32_t keysym, bool super, bool shift);

/* How the tool is started for an action; NULL for SHOT_NOTHING. */
const struct launch_entry *shotkeys_entry(enum shot_action action);

/* The programs' windows that can be seen (tabbed ones and those that draw
 * their own title bar; not the Menu, sheets or notices; not hidden ones),
 * topmost first, one "X Y WIDTH HEIGHT" line each, into out as a string.
 * How many bytes were written, not counting the end; a window whose line
 * does not fit whole is left out, with every one under it. */
size_t shotkeys_list_windows(const struct scene *s, char *out, size_t room);

#endif
