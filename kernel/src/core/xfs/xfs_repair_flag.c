/* `NEEDSREPAIR`: the superblock flag that says "do not mount me as I am"
 * (ROADMAP §3 R1).
 *
 * **Corruption met at run time is recorded, not only refused.** An inode
 * that is not an inode used to fail the one operation that read it and
 * nothing else: the board's root went on mounting read-write for weeks with
 * `/var/lib/binnacle` unreadable and its parent still naming it. Now the
 * first such read sets the incompat flag on disk — the flag Linux sets for
 * the same reason — and the next mount sees it: refused for normal use, and
 * accepted only by a mount made to repair it (`repair_mount`). */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"

int xfs_needsrepair_set(struct xfs *fs, bool on) {
    struct bbuf *b;
    uint32_t in;
    int rc = bcache_get(fs->cache, 0, &b);
    if (rc != KERR_OK) {
        return rc;
    }
    in = xfs_be32(b->data + XFS_SB_FEAT_INCOMPAT);
    in = on ? (in | XFS_FEAT_IN_NEEDSREPAIR) : (in & ~XFS_FEAT_IN_NEEDSREPAIR);
    xfs_put_be32(b->data + XFS_SB_FEAT_INCOMPAT, in);
    xfs_reseal(fs, b->data, fs->sectsize, XFS_SB_CRC);
    bcache_dirty(b);
    bcache_put(fs->cache, b);
    fs->needs_repair = on;
    /* At once, and the superblock's block alone: whatever else the cache
     * holds belongs to an operation that has not finished. */
    return bcache_flush_range(fs->cache, 0, 1);
}

/* The flag written now, with the line that says why. */
static void flag_now(struct xfs *fs, uint64_t ino) {
    kprintf("xfs: inode %llu is corrupt; the filesystem is flagged NEEDSREPAIR\n",
            (unsigned long long)ino);
    if (!fs->v5 || xfs_needsrepair_set(fs, true) != KERR_OK) {
        kprintf("xfs: NEEDSREPAIR not written (v4 has no such flag, or the write failed)\n");
    }
}

/* Whether this caller may write the superblock now: no lock, or the lock
 * held exclusive. A shared holder has readers beside it (L1, xfs.h). */
static bool may_write_now(const struct xfs *fs) {
    return fs->lock == NULL || fs->lock_exclusive_here;
}

int xfs_corruption_met(struct xfs *fs, uint64_t ino) {
    if (fs->repairing || !fs->mounted || fs->needs_repair) {
        return KERR_UCLEAN; /* repair's own work, a mount in progress, or flagged already */
    }
    if (!xfs_writable(fs)) {
        kprintf("xfs: inode %llu is corrupt; read-only, so not flagged for repair\n",
                (unsigned long long)ino);
        return KERR_UCLEAN;
    }
    if (!may_write_now(fs)) {
        kprintf("xfs: inode %llu is corrupt; NEEDSREPAIR is written when this read leaves\n",
                (unsigned long long)ino);
        fs->repair_flag_pending = true;
        fs->repair_flag_ino = ino;
        return KERR_UCLEAN;
    }
    flag_now(fs, ino);
    return KERR_UCLEAN;
}
