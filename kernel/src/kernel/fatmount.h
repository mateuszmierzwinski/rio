/* fatmount — a FAT volume behind the kernel's path-based filesystem calls.
 *
 * `xfsmount.c` is the one place the system calls reach for a filesystem, and
 * every one of its path-based calls asks the volume table first whether the
 * path lies on a FAT volume (`volumes_resolve_fat`); when it does, the call
 * is answered here instead. So a program sees `/boot` as a directory like
 * any other — `ls`, `cat`, `cp`, `mv`, `rm` — and nothing above the
 * filesystem layer learns that it is FAT.
 *
 * What FAT cannot hold is refused rather than pretended: no owners (all is
 * root's), no permission bits (directories 0755, files 0644), no links, no
 * symbolic links. `within` is the path inside the volume. */
#ifndef KERNEL_FATMOUNT_H
#define KERNEL_FATMOUNT_H

#include <stdint.h>

#include "core/fat/fat.h"
#include "core/vfs.h"
#include "core/xfs/xfs.h"

int fatmount_stat_full(struct fat *fs, const char *within, uint32_t *mode, uint64_t *size,
                       uint32_t *nlink);
int fatmount_list(struct fat *fs, const char *within, xfs_dirent_fn fn, void *self);
int fatmount_read_file(struct fat *fs, const char *within, uint32_t limit, uint8_t **out,
                       uint32_t *size);
int fatmount_write_at(struct fat *fs, const char *dir, const char *leaf, uint64_t off,
                      const void *bytes, uint32_t len, uint64_t now_s);
int fatmount_mkdir_p(struct fat *fs, const char *within, uint64_t now_s);
int fatmount_unlink_path(struct fat *fs, const char *within);
int fatmount_rename_path(struct fat *fs, const char *from, const char *to, uint64_t now_s);
int fatmount_truncate_path(struct fat *fs, const char *within, uint64_t size, uint64_t now_s);
int fatmount_counters(struct fat *fs, struct xfs_counters *out);

/* A mounted FAT volume as a vfs filesystem; `self` is its `struct fat`. */
/* The vfs operations below take the one FAT lock (fatmount.c says why); the
 * `fatmount_*` functions above are their unlocked bodies, called only by them.
 * A mount and a flush take it too. */
int fatmount_mount(struct fat *fs, struct bcache *cache);
int fatmount_flush(struct fat *fs);

/* **When a write to a file reaches the disk.** At once, by default: the
 * entry, both tables and FSInfo after every write, which is right for
 * /boot (a kernel image half-recorded does not boot) and was 1.4 MiB/s on a
 * stick, a full flush a page. With `later` a file's write only notes that a
 * flush is owed, and `fatmount_flush_owed` pays it: every second from the
 * USB watcher, and at sync, fsync, unmount and Safely remove. A stick pulled
 * without Safely remove can then lose the last second (Matt, 2026-12-29:
 * a "safely remove" in the right-click menu, and a warning when it was not
 * used). Names made, removed or moved are still flushed at once. */
void fatmount_flush_later(struct fat *fs, bool later);

/* The mounted volume scanned, and with `fix` repaired (core/fat, fat_check),
 * with nobody else in it meanwhile. KERR_NOMEM without memory for its
 * table of clusters; else fat_check's answer. */
int fatmount_check(struct fat *fs, bool fix, struct fat_check_report *r,
                   void (*progress)(void *self, uint32_t permille, const char *what), void *self);
int fatmount_flush_owed(struct fat *fs);

extern const struct vfs_ops fatmount_vfs_ops;

#endif
