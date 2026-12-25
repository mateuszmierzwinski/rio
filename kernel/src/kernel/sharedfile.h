/* sharedfile — a file on disk mapped `MAP_SHARED` by programs that write it.
 *
 * SQLite's write-ahead log keeps its index in a file (`-shm`) that every
 * connection maps shared and writable: what one writes the others must see at
 * once, and the file must have it afterwards. Until this, such a mapping was
 * refused (ENODEV: "no page cache to share") and every database Firefox opens
 * in WAL mode failed.
 *
 * **One object a file, while anybody maps it so.** The object holds the
 * file's pages in frames of its own; every mapping of the file, in any
 * process, maps those frames (`file_ops.map_page`), so a store is seen by all
 * with no copy. The pages a mapping covers are read from the file when the
 * mapping is made, never at a fault (a fault may not sleep).
 *
 * **When the file has it.** The pages are written back when the last mapping
 * goes, at `fsync` of a descriptor of the file, at `msync`, and before a
 * `read` of the file through a descriptor (so a reader sees what mappers
 * stored). A power cut before that loses the stores, as on Linux before its
 * writeback. A `write` through a descriptor is read into the pages it covers,
 * and a truncate zeroes what it cut off. Nothing past the file's end is
 * written back: a mapping does not grow a file.
 *
 * **What is not like Linux.** A page past the file's end reads as zeroes and
 * takes stores that are then lost; Linux sends SIGBUS. An object holds at
 * most `SHAREDFILE_MAX_PAGES` of its file and there are `SHAREDFILE_MAX`
 * objects; past either, the mapping is refused as before. Every page of the
 * object is written at a write-back, changed or not.
 *
 * The object is found by the file's path as its descriptors know it, and
 * follows a file unlinked while open to its hidden name (`sharedfile_moved`),
 * so a new file of the old name never meets the old one's pages. */
#ifndef MINIKERN_KERNEL_SHAREDFILE_H
#define MINIKERN_KERNEL_SHAREDFILE_H

#include <stdbool.h>
#include <stdint.h>

#include "kernel/file.h"

#define SHAREDFILE_MAX 64u
#define SHAREDFILE_MAX_PAGES 4096u /* 16 MiB of one file */

/* The object of the file at `path` into *out, with a reference for the
 * caller's mapping, its pages for `[offset, offset + span)` loaded. `writes`
 * says the mapping may store. May sleep. KERR_NODEV past a limit, KERR_NOMEM
 * without memory. */
int sharedfile_attach(const char *path, uint64_t offset, uint64_t span, bool writes,
                      struct file **out);

/* Whether somebody maps the file at `path` shared now. */
bool sharedfile_live(const char *path);

/* Writes the object's pages to its file, if the path has one. May sleep. */
int sharedfile_flush_path(const char *path);

/* The same for a mapping's object; KERR_OK for any other file. */
int sharedfile_flush_object(struct file *f);

/* A descriptor wrote `[off, off + n)` of the file: the pages are read again. */
void sharedfile_wrote(const char *path, uint64_t off, uint64_t n);

/* The file is `size` long now: what the object holds past it is zeroed. */
void sharedfile_truncated(const char *path, uint64_t size);

/* The file at `from` is at `to` now (unlinked while open). */
void sharedfile_moved(const char *from, const char *to);

/* The file at `path` is gone (removed with no descriptor left, or replaced
 * by a rename): its object serves its mappings to their end and is written
 * nowhere. */
void sharedfile_forget(const char *path);

/* How many objects there are and the pages they hold: `/proc/filecache`. */
void sharedfile_report(uint32_t *objects, uint64_t *pages, uint64_t *writebacks);

#endif
