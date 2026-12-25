/* filepages — the page cache in the kernel (core/pagecache.h): what a
 * descriptor of a file on this kernel's XFS reads and writes, and what a
 * shared mapping of one maps (plans K5.3, K6.1).
 *
 * **What a program may rely on.** A `write` is in memory when it returns and
 * every reader of the file sees it at once, through a descriptor, a shared
 * mapping or `stat`. It is on the disk within about two seconds, by the
 * flusher thread (`FILEPAGES_FLUSH_NS`), and at once after `fsync`,
 * `fdatasync`, `msync`, `sync`, before a shutdown, a restart or hibernation,
 * and before anything reads the file past the cache (`execve`, a private
 * mapping). A power cut loses at most the writes of those seconds.
 *
 * **Every hand-over to the filesystem is followed at once by its
 * checkpoint** (`to_the_device`). The filesystem's log records inodes only:
 * its directories and allocation trees are written in place, so a batch left
 * in its cache would be, after a power cut, half-written structures with
 * nothing to replay. "Append to the log and apply behind" (plan K6.1 as first
 * written) needs a log of everything, which this filesystem does not have
 * yet. Until it does, what is deferred is the hand-over, never the
 * checkpoint: the disk changes in whole batches, one every two seconds
 * instead of one a `write`, and operations by path (create, remove, rename)
 * still checkpoint before they return.
 *
 * **Not as Linux:** what a mapping stored reaches the filesystem at
 * `msync`, `fsync`, the last unmap and `sync`, not by the flusher (nothing
 * says which pages were stored into, so each of those writes every page the
 * file has in memory); a page past the file's end reads as zeroes and takes
 * stores that are lost, with no SIGBUS; a file cut while mapped keeps its old
 * pages in the mappings that have them.
 *
 * Files on other filesystems (FAT, netfs, an overlay) are not here: their
 * descriptors read and write as before.
 *
 * `minikern.writethrough` is the control: every write is handed over and
 * checkpointed before it returns, as before 2026-12-24. */
#ifndef MINIKERN_KERNEL_FILEPAGES_H
#define MINIKERN_KERNEL_FILEPAGES_H

#include <stdbool.h>
#include <stdint.h>

#include "kernel/file.h"

struct pagecache_file;

#define FILEPAGES_FLUSH_NS 2000000000ull

/* The ports, the filesystem's hooks and the flusher thread. */
int filepages_install(void);

/* Every write reaches the device before it returns (the control). */
void filepages_write_through(bool on);

/* The pages of the regular file at `path`, held once more. KERR_NOTSUP when
 * the file is not on this kernel's XFS: the caller reads and writes by path. */
int filepages_open(const char *path, struct pagecache_file **out);
void filepages_close(struct pagecache_file *f);

/* Up to n bytes at off into the caller's (user) buffer; n bytes from it.
 * Through a kernel copy: the user's pages may fault. */
int32_t filepages_read(struct pagecache_file *f, void *buf, uint32_t n, uint64_t off);
int32_t filepages_write(struct pagecache_file *f, const void *buf, uint32_t n, uint64_t off);

int filepages_size(struct pagecache_file *f, uint64_t *size);
int filepages_truncate(struct pagecache_file *f, uint64_t size);

/* `fsync`: the file to the filesystem and the filesystem to the device. */
int filepages_sync(struct pagecache_file *f);

/* Everything to the filesystem: `xfsmount_flush` asks this first and
 * checkpoints after (`sync`, shutdown, hibernation). */
int filepages_flush_all(void);

/* What programs wrote to the file at `path` to the disk, for a reader that
 * goes past the cache (a private mapping, `execve`). */
void filepages_flush_path(const char *path);

/* A file a `MAP_SHARED` mapping of [offset, offset + span) holds, with one
 * reference: its pages are the cache's. `stores` when the mapping may write. */
int filepages_map(struct pagecache_file *f, uint64_t offset, uint64_t span, bool stores, struct file **out);

/* `msync` of a mapping's file from `filepages_map`; KERR_OK for any other. */
int filepages_msync(struct file *mapped);

/* A volume is about to be unmounted. */
void filepages_forget_volume(uint64_t volume);

/* Bytes held and, of those, dirty: `/proc/meminfo`. */
void filepages_sizes(uint64_t *held, uint64_t *dirty);

/* `/proc/filepages`. */
uint32_t filepages_report(char *out, uint32_t room);

/* Frees clean pages for the allocator: how many. Does not sleep. */
uint32_t filepages_shrink(uint32_t pages);

#endif
