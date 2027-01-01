/* print: a file handed to the print service (plan E5.7): the `lp` tool is
 * run on it and what it said is kept for the window to show. */
#ifndef RIO_PICTURES_PRINT_H
#define RIO_PICTURES_PRINT_H

#include <stdbool.h>
#include <stddef.h>

#define PRINT_TOOL "/usr/bin/lp"
#define PRINT_SAID 160u

/* `tool` run on `path` (PRINT_TOOL on the board; a test gives its own):
 * true when it took the file. What it said, or why it could not be run, is
 * put in `said` (PRINT_SAID bytes) as one line for a person. */
bool print_file(const char *tool, const char *path, char *said);

#endif
