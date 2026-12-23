/* files_io — a folder read from the disk into a files_list (see files.h). */
#ifndef RIO_FILES_IO_H
#define RIO_FILES_IO_H

#include "files.h"

/* The folder's entries, unsorted, without "." and "..": 0, or -1 with errno
 * (not a folder, not allowed, gone). A name too long for its room is counted
 * in `more`, not shown cut: a cut name would open something else. */
int files_read(const char *path, struct files_list *out);

#endif
