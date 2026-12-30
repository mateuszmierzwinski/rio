/* chooser: a file or a folder asked for with Files' chooser (`rio-files
 * -choose open|save|folder [-name NAME] FOLDER`, as the editor, Paint and
 * the players ask): Files is run by itself, with no shell between, and its
 * one line of output is the path chosen. The window that asks waits for it
 * and answers nothing meanwhile. */
#ifndef RIO_ARCHIVE_CHOOSER_H
#define RIO_ARCHIVE_CHOOSER_H

#include <stdbool.h>
#include <stddef.h>

/* A file to open, the chooser starting in `folder`: its path into `path`.
 * False when the chooser was closed, could not be run, or said something
 * that is no path from the root. */
bool chooser_open(const char *folder, char *path, size_t room);

/* A folder, the same way. */
bool chooser_folder(const char *folder, char *path, size_t room);

/* A file to save to, with `name` offered. */
bool chooser_save(const char *folder, const char *name, char *path, size_t room);

#endif
