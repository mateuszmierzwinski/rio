/* xfsmount — mounting the filesystem that is on the disk.
 *
 * The XFS implementation came across whole and host-tested against
 * filesystems `mkfs.xfs` made. What it has never had on this architecture is
 * a **real device** beneath it, and this is what connects the two: the
 * buffer cache over whichever storage adapter the board turned out to have
 * — NVMe, an SD card, or the emulator's virtio disk — and XFS over that.
 *
 * It mounts **read-only by default**, and that is not timidity. A
 * filesystem's log tells you whether it was unmounted cleanly, and this
 * implementation refuses a dirty one rather than replaying it: replaying
 * another implementation's log correctly is a larger piece of work than
 * writing one, and getting it subtly wrong corrupts a filesystem that was
 * merely dirty. Read-only is the state in which that refusal costs nothing.
 */
#ifndef MINIKERN_KERNEL_XFSMOUNT_H
#define MINIKERN_KERNEL_XFSMOUNT_H

#include <stdbool.h>
#include <stdint.h>

/* For `xfs_attr_fn`, the shape of an attribute listing's callback. This
 * header otherwise names no filesystem type, which is why it had no
 * filesystem include until attributes needed one. */
#include "core/xfs/xfs.h"

/* Mounts the filesystem on the attached disk. KERR_NODEV when there is no
 * disk, and whatever the filesystem says when there is one it will not
 * accept — which includes a dirty log, a feature set it does not fully
 * understand, and something that is not XFS at all. Each of those is a
 * different diagnosis and is reported as one. */
/* The mounted filesystem, for reporting counters only it holds. */
const struct xfs *xfsmount_fs(void);

int xfsmount_attach(void);

/* Mounts the filesystem again from the disk, dropping the block cache
 * first so that it is read as a fresh boot would read it. */
int xfsmount_remount(void);

/* Leaves the next logged transaction without its unmount record, so that
 * the filesystem is left as a power cut would leave it. */
void xfsmount_leave_log_dirty(bool on);

/* Whether the mounted filesystem's log held uncommitted work, which is why
 * it is read-only. */
bool xfsmount_log_was_dirty(void);

/* Whether that dirty log was replayed, which is what makes the filesystem
 * writable again rather than merely readable. */
bool xfsmount_log_replayed(void);

/* Refuses to replay, so a test can show the read-only fallback still
 * works — what a kernel does when it meets a log item it cannot apply. */
void xfsmount_refuse_replay(bool on);

/* Walks the root directory and prints what is there, with sizes: the
 * cheapest proof that a filesystem has really been read rather than merely
 * opened. Returns how many entries it saw, or a negative error. */
int32_t xfsmount_list_root(void);

/* Reads a file whole and reports its first bytes and its length, which
 * proves the extent map and the data path rather than just the metadata. */
int xfsmount_show_file(const char *path);

/* The largest file that is taken whole: a program to run, a file to map. The
 * limit is on the memory, one piece of that size, until a page cache reads
 * what is touched (ROADMAP 2). It was 64 MiB; Vulkan's conformance suite is
 * one program of 72. */
/* The whole file into the caller's memory, which holds `expected` bytes:
 * KERR_AGAIN when the file is not that size (any more), KERR_NOTSUP for a
 * path that is not on this kernel's own XFS. */
int xfsmount_read_file_into(const char *path, uint8_t *buf, uint32_t expected);

/* What names a file's contents for a cache: its volume and inode, and its
 * size now. KERR_NOTSUP for a path that is not on this kernel's own XFS. */
int xfsmount_file_key(const char *path, uint64_t *volume, uint64_t *ino, uint64_t *size);

/* Names who is told, before it happens, that a path's file is truncated,
 * removed or replaced by a rename. The hook may look the path up. */
void xfsmount_set_change_hook(void (*hook)(const char *path));

#define WHOLE_FILE_MAX_BYTES (256u * 1024u * 1024u)

/* Reads a file into memory the caller must free with `kfree`. Reports the
 * size. KERR_NOENT when it is not there, KERR_NOMEM when it does not fit,
 * KERR_FBIG when it is larger than `limit` — which is a refusal and not a
 * truncation, because half a program is not a program. */
/* A path's owner, group and mode. Reported, not enforced: the rule needs to
 * know who is asking, and this layer does not know about processes. */
int xfsmount_stat(const char *path, uint32_t *uid, uint32_t *gid, uint32_t *mode);

/* A path's mode, size and link count, which is what a `stat` needs and what
 * `xfsmount_stat` leaves out: it answers the ownership question the
 * permission checks ask, and a program wants to know how big a file is. */
int xfsmount_stat_full(const char *path, uint32_t *mode, uint64_t *size, uint32_t *nlink);

/* Lists any directory, not only the root. The callback is the filesystem's
 * own dirent shape; stopping early is a non-zero return, as `xfs_dir_list`
 * defines it. **The callback runs with the volume lock held** (ROADMAP §3
 * L1): it must not enter a filesystem, or it waits for itself. */
int xfsmount_list(const char *path, xfs_dirent_fn fn, void *self);

/* A page's worth, which is what the swap device moves. */
#define XFSMOUNT_PAGE_BYTES 4096u

/* Where each page of a file lives on the device, as byte offsets.
 *
 * It is what makes a swap **file** work on a filesystem this kernel mounts
 * read-only: a swapfile's blocks are allocated once by whoever created it
 * and only ever overwritten, which changes no metadata. A file with a hole
 * or an unwritten extent is refused — there is nowhere to put a page — so a
 * sparse file cannot be swap, which is also `swapon`'s rule on Linux.
 *
 * KERR_NODEV with no filesystem, KERR_INVAL for a file that is too small or
 * not fully allocated. */
int xfsmount_map_file(const char *path, uint64_t *offsets, uint32_t max, uint32_t *pages);

int xfsmount_read_file(const char *path, uint32_t limit, uint8_t **out, uint32_t *size);

/* Up to `len` bytes of a file at `off`, by path, through whichever
 * filesystem the path is on — without the whole file in memory, which is
 * what a read-write descriptor needs: a database is read a page at a time
 * from wherever the page is. `*got` is short only at the end of the file. */
int xfsmount_read_path_at(const char *path, uint64_t off, void *buf, uint32_t len,
                          uint32_t *got);

/* The largest file a range is taken from by reading it whole (a mount with
 * no ranged read). */
#define XFSMOUNT_RANGE_WHOLE_MAX (16u * 1024u * 1024u)

/* Hashes a file **without holding it in memory**, and reports its size.
 *
 * Reading a file whole is the obvious way to checksum one and it stops
 * working at the first file worth checksumming: a five-megabyte video on a
 * real drive is larger than this kernel's heap, so `xfsmount_read_file`
 * answers `KERR_FBIG` and proves nothing. This walks it in chunks, which
 * also means the extent list is followed to its end — the thing a single
 * first-block read never exercises. */
int xfsmount_hash_file(const char *path, uint8_t digest[32], uint64_t *size);

/* What a file on an XFS volume is: its inode, size, owner and mode (plan
 * X1.4: a named area's member is known by what it executed). KERR_NOTSUP for
 * a file on another kind of mount, which has no inode to name it by. */
int xfsmount_identity(const char *path, uint64_t *ino, uint64_t *size, uint32_t *uid, uint32_t *mode);

/* How the last mount's lookups were answered: through the directory's hash
 * index, or by walking every entry. Reported rather than asserted — a zero
 * in the first is the difference between an index that works and one that
 * is never reached. */
void xfsmount_lookup_counts(uint64_t *hashed, uint64_t *walked);

/* ── writing ───────────────────────────────────────────────────────────── */

/* Whether this filesystem may be written: it is mounted, the device is not
 * read-only, and it carries no feature that places obligations on a writer
 * this kernel does not meet. */
bool xfsmount_writable(void);

/* The write operations, on names **in the root directory**.
 *
 * Root-relative because that is what the write path can reach: adding and
 * removing entries is implemented for a directory that still fits in its
 * inode, and resolving a parent would promise more than the layer below
 * delivers. Enough to exercise every operation, which is what they had
 * never been — `xfs_create` had no caller at all before this.
 */
int xfsmount_create(const char *name, uint16_t mode);

/* Writes `bytes` into `leaf` inside the directory `dir` names, creating the
 * file if it is not there. **The directory must already exist**: this
 * writer has no `mkdir`, so a missing one is reported rather than created
 * (`KERR_NOENT`). */
int xfsmount_write_into(const char *dir, const char *leaf, const void *bytes, uint32_t len);

/* Writes at an offset into `dir/leaf`, creating the file if absent. This is
 * what a writable descriptor uses, so that it writes through rather than
 * holding a whole file in memory. */
/* The root volume's 128-byte chunks written to the log and left out as unchanged, since the mount. */
void xfsmount_log_chunks(uint64_t *logged, uint64_t *spared);

/* Whether `path` (absolute, resolved) is on one of this kernel's XFS volumes and not on a filesystem mounted
 * over it (/proc, /dev, /sys, an overlay, a FAT volume, netfs). */
bool xfsmount_is_of_the_disk(const char *path);

/* For `/proc/primcost`: cycles of a cache block taken and let go, an inode read, a group header fetched and
 * a path looked up (from memory after the first), on the root volume. */
void xfsmount_primcosts(uint64_t out[4]);

/* Path lookups answered from the last few looked up, and those that walked (`/proc/kcost`). */
void xfsmount_lately_counts(uint64_t *from_memory, uint64_t *walked);

/* A file made in `dir` with `permissions`, empty, in one transaction; `*made` false when it was there already
 * (then nothing was changed). KERR_NOTSUP when `dir` is not on this kernel's XFS. */
struct xfsmount_made {
    uint64_t volume, ino; /* the new file, as the page cache names files; ino 0: nothing was made */
};
/* Whether the caller may add a name to a directory with this owner, group and mode: asked by
 * `xfsmount_make_file` of the directory it has looked up, when the name is not there (NULL: not asked). */
typedef bool (*xfsmount_may_fn)(uint32_t uid, uint32_t gid, uint32_t mode);
int xfsmount_make_file(const char *dir, const char *leaf, uint32_t permissions, xfsmount_may_fn may_add, bool *made,
                       struct xfsmount_made *what);

int xfsmount_write_at(const char *dir, const char *leaf, uint64_t off, const void *bytes,
                      uint32_t len);

/* Makes `path` a directory, and every directory above it. An existing
 * component is not an error, which is what makes this safe on every boot. */
int xfsmount_mkdir_p(const char *path);

/* Makes one directory, with exactly these permission bits: KERR_EXIST when
 * the name is taken, the lookup's error when its parent is not there. */
int xfsmount_mkdir(const char *path, uint32_t mode);
int xfsmount_write(const char *name, uint64_t off, const void *buf, uint32_t len);

/* Reads a range of a file in the root directory. The whole-file reader
 * needs the file to fit in one allocation, which a test that fills an
 * allocation group deliberately does not. */
int xfsmount_read_at(const char *name, uint64_t off, void *buf, uint32_t len);

/* `base` with the calling process's umask applied: a create's mode. */
uint32_t xfsmount_create_permissions(uint32_t base);
/* Extended attributes of a file in the root directory. Names carry Linux's
 * namespace prefix (`user.`, `trusted.`, `security.`), which the filesystem
 * translates into the flag it stores. */
int xfsmount_attr_set(const char *name, const char *attr, const void *value,
                      uint32_t valuelen);
int xfsmount_attr_get(const char *name, const char *attr, void *out, uint32_t room,
                      uint32_t *valuelen);
int xfsmount_attr_remove(const char *name, const char *attr);
/* `xfsmount_attr_list`'s callback runs with the volume lock held: it must not
 * enter a filesystem. */
int xfsmount_attr_list(const char *name, xfs_attr_fn fn, void *self);

int xfsmount_link(const char *existing, const char *newname);
int xfsmount_rename(const char *from, const char *to);
int xfsmount_unlink(const char *name);

/* Removes a name given a full path, resolving its parent directory. Unlike
 * `xfsmount_unlink` it is not limited to the root. A correct directory is
 * refused (that is `rmdir`); one whose inode is broken is removed, which is
 * how a bad entry gets cleared. */
int xfsmount_unlink_path(const char *path);

/* Removes an empty directory by path (rmdir): KERR_NOTEMPTY when it is not. */
int xfsmount_rmdir_path(const char *path);

/* Makes a symbolic link at `path` holding `target`.
 *
 * The target lives inside the inode, so it is bounded by the literal area —
 * KERR_NAMETOOLONG past that, rather than a half-written structure. */
int xfsmount_symlink(const char *path, const char *target);

/* A second name for an existing file. KERR_XDEV across volumes, because a
 * hard link is an inode number and that means nothing outside the
 * filesystem that issued it. */
int xfsmount_link_path(const char *from, const char *to);

/* The longest symlink target this mount can store, or zero when nothing is
 * mounted. A caller that must refuse one should ask rather than quote a
 * constant: the bound is the inode's literal area. */
uint32_t xfsmount_symlink_limit(void);

/* Sets a path's permission bits. The file-type bits are preserved, so this
 * cannot change what kind of thing something is. */
int xfsmount_chmod_path(const char *path, uint32_t mode);

/* Sets a path's owner and group; `XFS_OWNER_UNCHANGED` leaves one alone. */
int xfsmount_chown_path(const char *path, uint32_t uid, uint32_t gid);

/* Reads a path's owner and group, which `stat` does not report here. */
int xfsmount_owner_of(const char *path, uint32_t *uid, uint32_t *gid);

/* Writes every dirty buffer to the device. What `fsync` reaches: the cache
 * does not record which buffers belong to which inode, and a sync that
 * missed the inode while writing the data back would be worse than one that
 * writes more than it had to. */
int xfsmount_flush(void);

/* `fsync` for a path. This kernel's own XFS flushes its whole cache (see
 * xfsmount_flush). A mounted filesystem has nothing held here to flush:
 * netfs sends every write and waits for the server to answer it, so what
 * remains is the server's own durability, which no request can change. */
/* The mounted filesystems that put off a flush (a FAT stick), flushed: an fsync's last step. */
int xfsmount_sync_mounted(void);
int xfsmount_sync_path(const char *path);

/* Makes a path's file `size` bytes, freeing the blocks it no longer needs. */
int xfsmount_truncate_path(const char *path, uint64_t size);

/* Installs the reader for the creating process's umask.
 *
 * Installed rather than called, because this module must not learn what a
 * process is: `uspace` depends on it for `execve`, so an include the other
 * way would invert the layering. The wall clock arrived here the same way.
 * Until one is installed the mask is zero and a create grants what it
 * always did. */
void xfsmount_set_umask_source(uint32_t (*source)(void));

/* `FITRIM` on the volume holding `path`: every free extent at least
 * `minlen` bytes long within [start, start + len) is discarded. *trimmed is
 * the bytes that reached. KERR_NOTSUP on FAT, or on a device that cannot
 * discard; KERR_INVAL for a range shorter than one block. */
int xfsmount_trim(const char *path, uint64_t start, uint64_t len, uint64_t minlen,
                  uint64_t *trimmed);

/* The volume holding `path`, as block and inode counts. */
int xfsmount_counters(const char *path, struct xfs_counters *out);

/* Sets a path's access and modification times. */
int xfsmount_utimes_path(const char *path, uint64_t atime_s, uint64_t mtime_s);

/* A file's access, modification and change times, in seconds; KERR_NOTSUP
 * off the root XFS's volumes. */
int xfsmount_times(const char *path, uint64_t *atime_s, uint64_t *mtime_s, uint64_t *ctime_s);

/* Moves a name within one volume. KERR_XDEV across two, because a rename is
 * not a copy. This is the mechanism a bounded log file rotates with: there
 * is no ftruncate either, so moving the file aside is the only option. */
int xfsmount_rename_path(const char *from, const char *to);

/* The same, refused with KERR_EXIST when `to` is there (RENAME_NOREPLACE):
 * one step under the volume's lock. KERR_INVAL off the XFS volumes. */
int xfsmount_rename_new(const char *from, const char *to);

/* Reads a symbolic link's target into `out`, without a terminator.
 *
 * KERR_INVAL for anything that is not a link, which is what readlink(2)
 * answers: a caller handed a file's contents instead would have no way to
 * tell a link to "hello" from a file containing the word. */
int xfsmount_readlink(const char *path, char *out, uint32_t max, uint32_t *got);

/* A name's inode and its link count, which is how a test of `link` and
 * `unlink` checks what they did rather than that they returned 0. */
int xfsmount_inode_of(const char *name, uint64_t *ino, uint32_t *nlink);

/* A name's data extents and its b-tree root's level in the inode (0 when
 * the extents are held in the inode itself): how a test of the fork writer
 * checks the shape it built. */
int xfsmount_fork_shape(const char *name, uint32_t *extents, uint32_t *root_level);

/* Prints the root directory's shape. For a failure in the write path,
 * where "it stopped being a directory" needs to say which field says so. */
void xfsmount_root_shape(void);

/* Chunks of inodes the allocator had to add. Zero means a test that
 * created many files never actually needed one. */
uint64_t xfsmount_inode_chunks_added(void);

/* Leaves split because they filled: what makes a node directory grow
 * rather than merely exist. */
uint64_t xfsmount_leaf_splits(void);

/* Attribute forks that outgrew the inode and became a leaf block. */
uint64_t xfsmount_attrs_to_leaf(void);

/* Allocations that had to leave the group they asked for. */
uint64_t xfsmount_alloc_other_group(void);

/* Puts the allocator's old single-group behaviour back, so that a test can
 * show a full group refusing a write that the search satisfies. */
void xfsmount_single_group(bool on);

/* Directories that changed shape, by the shape reached. A zero in either is
 * the difference between growth that works and growth never reached. */
void xfsmount_growth_counts(uint64_t *to_block, uint64_t *to_leaf, uint64_t *to_node,
                            uint64_t *data_blocks);

/* **The live check (ROADMAP §3 L2)** of the XFS volume `path` is on: the
 * boot check's passes (`minikern.xfs_repair=check`) over the mounted volume,
 * under its lock taken shared — reads go on, writers wait — after a flush,
 * writing nothing itself. The answer is the check's (`xfs_check_live`):
 * KERR_OK clean, KERR_UCLEAN something found, another error the check did not
 * finish (`r->refused`); KERR_NOTSUP for a path on another filesystem,
 * KERR_NODEV for none, KERR_BUSY while another check runs. */
int xfsmount_check(const char *path, struct xfs_repair_report *r);

/* **The live repair (ROADMAP §3 L3)** of the XFS volume `path` is on: the boot
 * repair over the mounted volume, its lock held shared — reads served
 * throughout, writers waiting — each changed directory or inode locked for its
 * change. The answers are `xfs_repair_live`'s. */
int xfsmount_repair(const char *path, struct xfs_repair_report *r);

/* ── where things lie on a volume (plan K10.11: a defragmenter's picture) ──
 * Blocks are counted from the volume's first, group after group. */

/* The file at `path` says it will grow to `bytes` (core, xfs_expect_size): the
 * allocator places its next runs where all of it has room. KERR_NOTSUP for
 * a file on another filesystem. */
int xfsmount_expect_size(const char *path, uint64_t bytes);

/* One run of a file's blocks. */
struct xfsmount_run {
    uint64_t first;  /* the volume's block it starts at */
    uint32_t blocks;
};

/* The runs of the file at `path`, in the file's order, neighbours joined: at
 * most `room` into `out`, and `*count` how many it has in all (more than
 * `room` when they did not fit). `*volume_blocks` is the volume's size.
 * KERR_NOTSUP for a file on another filesystem (FAT, netfs), KERR_ISDIR for
 * a folder. */
int xfsmount_file_runs(const char *path, struct xfsmount_run *out, uint32_t room, uint32_t *count,
                       uint64_t *volume_blocks);

/* The volume `path` is on as `cells` equal parts: `level[i]` is how full
 * part i is, 0 (empty) to 9 (full), from the free-space trees. KERR_NOTSUP
 * for another filesystem, KERR_NOMEM without memory for the count. */
int xfsmount_space_map(const char *path, uint8_t *level, uint32_t cells, uint64_t *volume_blocks);

/* ── files by inode: what the page cache reads and writes through ────────
 *
 * `volume` and `ino` are `xfsmount_file_key`'s. None of these looks a path
 * up, and **none of them reaches the device**: a write or a truncate is in
 * the filesystem's own cache and log until `xfsmount_checkpoint` (or any of
 * the calls above that flush). The page cache checkpoints straight after
 * its batch, so that a file's length is not long on the device without its
 * contents. KERR_NODEV when the volume is not mounted,
 * KERR_NOENT when the inode is not a regular file any more. */
int xfsmount_ino_size(uint64_t volume, uint64_t ino, uint64_t *size);
int xfsmount_ino_read(uint64_t volume, uint64_t ino, uint64_t off, void *buf, uint32_t len, uint32_t *got);
int xfsmount_ino_write(uint64_t volume, uint64_t ino, uint64_t off, const void *buf, uint32_t len);
int xfsmount_ino_truncate(uint64_t volume, uint64_t ino, uint64_t size);

/* Writes the log and the blocks of every volume the calls above changed to
 * the device, and marks their logs clean. */
int xfsmount_checkpoint(void);
/* What an `fsync` needs of them (plan K6.5): the log forced to the device
 * and files' contents after it. The volumes stay behind: the blocks the
 * log describes are written in place by the next checkpoint. */
int xfsmount_force_log(void);

/* Every operation by path checkpoints before it returns (the control,
 * `minikern.writethrough`), as all did before 2026-12-25. */
void xfsmount_write_through(bool on);

/* Whether such a change waits for a checkpoint. */
bool xfsmount_is_behind(void);

/* What the page cache is asked and told (it lives above this layer). */
struct xfsmount_cache_hooks {
    /* The length programs see of a file the cache holds; false (and `*size`
     * untouched) when it holds none. */
    bool (*size)(uint64_t volume, uint64_t ino, uint64_t *size);
    /* The kernel is about to write or cut the file by path, behind the cache. */
    void (*changing)(uint64_t volume, uint64_t ino);
    /* A name of the file is about to go; `nlink` names it has now. */
    void (*removing)(uint64_t volume, uint64_t ino, uint32_t nlink);
    /* Whether the cache holds anything the filesystem lacks. Does not sleep. */
    bool (*behind)(void);
    /* The file is about to be read from the filesystem past the cache (a
     * program run, a private mapping, the kernel's own readers by path). */
    void (*reading)(uint64_t volume, uint64_t ino);
    /* Everything programs wrote and the filesystem lacks, into it: asked
     * before `xfsmount_flush` writes the filesystem to the device. */
    int (*flush_all)(void);
};
void xfsmount_set_cache_hooks(const struct xfsmount_cache_hooks *hooks);

/* Everything `stat` says of a file on this kernel's XFS, in one entry of
 * the volume (it was three: the mode, the owner, the times, each a walk of
 * the path). KERR_NOTSUP for a path on another filesystem, which the caller
 * asks in the three parts. */
struct xfsmount_attrs {
    uint32_t mode, nlink, uid, gid;
    uint64_t size;
    uint64_t atime_s, mtime_s, ctime_s;
    bool has_times;
};
int xfsmount_stat_whole(const char *path, struct xfsmount_attrs *a);

/* The names kept in memory (xfsmount.c, "names kept in memory"): whether
 * they are kept at all (`minikern.nonames` turns them off), forgetting them
 * (a volume mounted or unmounted, a repair), and how many look-ups of a
 * path's prefix were answered from memory and how many searched a directory. */
/* The root's transactions (core/xfs/xfs_txn.c): blocks changed outside any
 * operation since the mount (its own, a replay's, a repair's, or a path that
 * is not wrapped), and transactions that were not logged as one. */
void xfsmount_txn_counts(uint64_t *outside, uint64_t *in_parts);
void xfsmount_keep_names(bool on);
void xfsmount_forget_names(void);
void xfsmount_name_counts(uint64_t *found, uint64_t *searched);

#endif
