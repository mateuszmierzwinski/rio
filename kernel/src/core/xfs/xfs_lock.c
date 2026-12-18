/* The volume lock (ROADMAP §3 L1): who takes it and how is in xfs.h, "the
 * volume lock". Here: the holds, the R1 upgrade and the detector. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"

static uint64_t unlocked_entries;

void xfs_set_lock(struct xfs *fs, struct rwlock *lock) {
    fs->lock = lock;
}

/* The directory gather buffer is module scratch: a reader that would use it
 * must be alone (xfs.h). */
static bool reads_use_scratch(const struct xfs *fs) {
    return fs->dirblocks > 1u;
}

void xfs_enter_exclusive(struct xfs *fs) {
    if (fs->lock != NULL) {
        rwlock_take_exclusive(fs->lock);
        fs->lock_exclusive_here = true;
    }
}

void xfs_enter_shared(struct xfs *fs) {
    if (fs->lock == NULL) {
        return;
    }
    if (reads_use_scratch(fs)) {
        xfs_enter_exclusive(fs);
        return;
    }
    rwlock_take_shared(fs->lock);
    fs->lock_shared_here++;
}

/* R1 left pending by a reader: the flag written under an exclusive hold,
 * re-checked first — the volume may have been unmounted, flagged by another
 * reader's leave, or be under a check, in the gap between the two holds. */
static void write_pending_flag(struct xfs *fs) {
    xfs_enter_exclusive(fs);
    if (fs->repair_flag_pending && !fs->repairing) {
        fs->repair_flag_pending = false;
        (void)xfs_corruption_met(fs, fs->repair_flag_ino);
    }
    xfs_leave(fs);
}

void xfs_leave(struct xfs *fs) {
    if (fs->lock == NULL) {
        return;
    }
    if (fs->lock_exclusive_here) {
        fs->lock_exclusive_here = false;
        rwlock_give_exclusive(fs->lock);
        return;
    }
    fs->lock_shared_here--;
    rwlock_give_shared(fs->lock);
    if (fs->repair_flag_pending && fs->lock_shared_here == 0u) {
        write_pending_flag(fs);
    }
}

bool xfs_lock_held(const struct xfs *fs) {
    return fs->lock == NULL || fs->lock_exclusive_here || fs->lock_shared_here != 0u;
}

void xfs_lock_note_entry(const struct xfs *fs) {
    if (!xfs_lock_held(fs)) {
        unlocked_entries++;
    }
}

uint64_t xfs_unlocked_entries(void) {
    return unlocked_entries;
}
