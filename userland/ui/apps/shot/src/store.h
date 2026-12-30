/* store: screenshots on the disk. A picture is written as a PNG into
 * $HOME/Pictures/Screenshots under a name nothing has yet: the file is
 * made with O_EXCL, so whatever is there, a file or a link, is never
 * written over, and nothing that was there is ever deleted. Folders are
 * made 0755, files 0644. */
#ifndef RIO_SHOT_STORE_H
#define RIO_SHOT_STORE_H

#include <stddef.h>
#include <time.h>

#include "canvas.h"

/* <home>/Pictures/Screenshots made, with <home>/Pictures before it, where
 * they are not there yet; its path in `folder`. 0, or -1 with errno
 * (ENAMETOOLONG for too little room, ENOTDIR when a file stands in the way). */
int store_folder(const char *home, char *folder, size_t room);

/* The picture as a new file in `folder`, named for `when`; " (2)", " (3)"
 * and so on when the name is taken. Its path in `path`. 0, or -1 with
 * errno: EINVAL for a picture that is not written (no pixels, too large),
 * EEXIST when every numbered name is taken. A file that could not be
 * written whole is taken away again: it was this call's own. */
int store_new(const char *folder, const struct tm *when, const struct canvas *picture, char *path, size_t room);

/* The picture written over the file at `path`: the one exception to never
 * writing over, for the file this run of the tool made itself (the caller
 * sees to that). Written beside it first, then put in its place. 0, or -1
 * with errno. */
int store_over(const char *path, const struct canvas *picture);

#endif
