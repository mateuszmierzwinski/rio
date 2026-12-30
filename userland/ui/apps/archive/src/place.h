/* place: the disk as rio-archive asks about it and writes to it itself:
 * a file's first bytes and size, a folder's free room, new files and
 * folders under names nothing has, and which of an archive's entries are
 * there already. **Nothing that is there is written over or removed
 * here**: a new file or folder is made only under a name nothing has (a
 * link standing under the name counts as taken, and is not followed). */
#ifndef RIO_ARCHIVE_PLACE_H
#define RIO_ARCHIVE_PLACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "entries.h"

/* The first bytes of the file at `path` (up to `room`) into `head` with
 * their count, and the file's size. False when it cannot be read or is no
 * plain file. */
bool place_head(const char *path, uint8_t *head, size_t room, size_t *have, uint64_t *size);

/* The bytes free in the folder's file system; UINT64_MAX when the system does not say. */
uint64_t place_free_bytes(const char *folder);

bool place_is_folder(const char *path);

/* A new, empty folder `folder`/`stem`, or `stem` (2) and so on when taken,
 * 0755; its path into `out`. False when none could be made. */
bool place_new_folder(const char *folder, const char *stem, char *out, size_t room);

/* A new, empty file `folder`/`name`, numbered when taken, 0644, opened for
 * writing; its path into `out`. The file's number, or -1. */
int place_new_file(const char *folder, const char *name, char *out, size_t room);

/* The first path `folder`/`stem``suffix`, numbered when taken, that
 * nothing has, into `out`. Nothing is made. False when every number is taken. */
bool place_free_path(const char *folder, const char *stem, const char *suffix, char *out, size_t room);

/* How many of the wanted entries that are not folders are in `folder`
 * already: what an extraction with -k leaves as it is. */
uint32_t place_taken(const struct entries *list, const char *folder, const char *const *only, size_t onlys);

#endif
