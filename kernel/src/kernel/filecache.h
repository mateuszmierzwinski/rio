/* The filesystem's cache: a file's contents, read once and shared.
 *
 * Whoever needs a whole file in memory (`mmap` of a disk file, `execve` for
 * the program, a script's interpreter and the dynamic loader) asks here
 * instead of reading it. The first who asks reads it, the others wait for
 * that read and use the same bytes, and the bytes **stay when nobody uses
 * them any more**, until a program wants the memory: memory no program uses
 * is the cache's. Firefox's five processes read one 140 MB library five
 * times and held five copies, and every run of a program read it again
 * (2026-12-24).
 *
 * **What is served is never older than the file.** An entry is dropped when
 * its file is opened for writing, when the last writer closes it, when it is
 * truncated, removed or replaced by a rename, and when its size is not the
 * file's any more; and a file somebody has open for writing is not cached
 * at all. A program that still maps dropped contents keeps them: a mapping
 * is the file as it was at `mmap`, as it always was here.
 *
 * Only this kernel's own XFS volumes are cached: a network file changes
 * where nobody here is told. `minikern.nofilecache` is the control.
 * `/proc/filecache` counts; `/proc/meminfo` says `Cached` and counts what
 * is idle as available.
 */
#ifndef MINIKERN_KERNEL_FILECACHE_H
#define MINIKERN_KERNEL_FILECACHE_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

/* The whole file at `path`, at most `limit` bytes (KERR_FBIG beyond). The
 * bytes are shared and must not be written; give them back with
 * `filecache_done`. May sleep: for the disk, or for whoever reads the same
 * file already. */
int filecache_read_file(const char *path, uint32_t limit, const uint8_t **bytes, uint32_t *size);

/* The caller is done with bytes `filecache_read_file` gave. NULL is nothing. */
void filecache_done(const uint8_t *bytes);

/* The file at `path` changed or is about to: its cached contents are served
 * to nobody new. Called before the change, while the path still names it. */
void filecache_forget_path(const char *path);
/* The same for a file named as the filesystem names it: no path is looked up. */
void filecache_forget_file(uint64_t volume, uint64_t ino);

/* Frees idle contents until `pages` pages came back or none is idle; says
 * how many came. Never sleeps: the allocator calls it for a page fault. */
uint32_t filecache_shrink(uint32_t pages);

/* Whether `bytes`, given by `filecache_read_file`, are the cache's own page
 * frames (page-aligned, the last page's rest zero) and so may be mapped
 * into a program as they are. False for bytes read for one caller alone. */
bool filecache_frames(const uint8_t *bytes);

/* The page frame behind `at`, a byte of such bytes: what a mapping maps.
 * **Not `mmu_virt_to_phys`**: a file no run was found for lies in scattered
 * frames, seen through the kernel's window for areas. */
phys_t filecache_frame(const uint8_t *at);

/* The same for a caller that holds no kernel lock, of a file it holds mapped: false when the table of spread
 * files was changing meanwhile (then the caller goes the long way), true with the frame otherwise. */
bool filecache_frame_steady(const uint8_t *at, phys_t *frame);

void filecache_enable(bool on);

/* Bytes held, and bytes held that nobody uses (what a shrink can free). */
void filecache_sizes(uint64_t *held, uint64_t *idle);

/* `/proc/filecache`. */
uint32_t filecache_report(char *out, uint32_t room);

#endif
