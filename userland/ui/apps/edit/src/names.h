/* names — what the editor makes of a file's path: its name, whether it is
 * Markdown by that name, the window's title, the folder a chooser starts
 * in, and the name of the file a save is first written to. Pure. */
#ifndef RIO_EDIT_NAMES_H
#define RIO_EDIT_NAMES_H

#include <stdbool.h>
#include <stddef.h>

#define NAMES_PATH 1024u  /* a path's room, with its end */
#define NAMES_TITLE 48u   /* a window title's room (the window protocol's) */
#define NAMES_UNTITLED "Untitled"

/* The path's last part; the path itself when it has no '/'. */
const char *names_leaf(const char *path);

/* Whether the name ends in .md or .markdown, in any case. */
bool names_is_markdown(const char *path);

/* The window's title: the file's name ("Untitled" for an empty path), cut
 * with "..." when it is too long, a '*' after it when there are unsaved
 * changes, then " - Text Editor". Always fits `title`. */
void names_title(const char *path, bool modified, char title[NAMES_TITLE]);

/* The folder the path's file is in, into `folder` (NAMES_PATH of room): "/"
 * for a file of the root, `otherwise` for an empty path or one with no '/'. */
void names_folder(const char *path, const char *otherwise, char *folder);

/* The file a save of `path` is written to before it takes the path's place:
 * beside it, hidden, with `number` in its name. False when it does not fit
 * NAMES_PATH. */
bool names_temporary(const char *path, unsigned number, char *out);

#endif
