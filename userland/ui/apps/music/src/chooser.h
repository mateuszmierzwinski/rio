/* chooser — a file asked for with the file manager's chooser (plan E4.15):
 * `rio-files -choose open|save` run by itself, with no shell between, its
 * one line of output the path chosen. The caller waits for it. */
#ifndef RIO_MUSIC_CHOOSER_H
#define RIO_MUSIC_CHOOSER_H

#include <stdbool.h>
#include <stddef.h>

/* A file to open, the chooser starting in `folder`. False when it was
 * closed without a choice, or could not be run. */
bool chooser_open(const char *folder, char *path, size_t room);

/* A file to save as, `name` offered. */
bool chooser_save(const char *folder, const char *name, char *path, size_t room);

#endif
