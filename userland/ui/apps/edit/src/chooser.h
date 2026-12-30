/* chooser — a file asked for with Files' chooser (`rio-files -choose ...`,
 * as Sound Recorder asks): the program is run by itself, with no shell
 * between, and its one line of output is the path chosen. The editor's
 * window waits for it and answers nothing meanwhile. */
#ifndef RIO_EDIT_CHOOSER_H
#define RIO_EDIT_CHOOSER_H

#include <stdbool.h>
#include <stddef.h>

/* A file to open, the chooser starting in `folder`: its path into `path`
 * (`room` bytes). False when the chooser was closed, could not be run, or
 * said something that is no path. */
bool chooser_open(const char *folder, char *path, size_t room);

/* A file to save to, the chooser starting in `folder` with `name` offered. */
bool chooser_save(const char *folder, const char *name, char *path, size_t room);

#endif
