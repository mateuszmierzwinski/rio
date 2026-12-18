/* Repair, R3 (second half): bad inodes cleared.
 *
 * **A bad inode's blocks are found by owner, not through its fork.** Its
 * fork is exactly the part of it that cannot be believed, so its extents
 * are taken from the reverse map instead: every record whose owner is that
 * inode — data, attribute fork and fork b-tree blocks alike — is collected
 * in one walk of every group's map, then given back the way the writer
 * gives any block back (`xfs_free_owned`; a data block on a filesystem with
 * reflink goes through `xfs_free_data`, which frees it only when no other
 * file still shares it). Without a reverse map there is no way to find them,
 * and a bad inode is refused rather than its space leaked.
 *
 * A cleared directory's blocks are read for the names they held first
 * (xfs_repair_salvage.c). The inode is then made free: in the inode b-trees,
 * the counters, and on disk as a free inode (`xfs_inode_clear`). */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

/* Whether `owner` is one of the bad inodes, which are listed in inode
 * order because the table was filled in inode order. */
static bool is_bad(const struct xfs_rp *rp, uint64_t owner) {
    uint32_t lo = 0, hi = rp->nbad;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (rp->bad[mid] == owner) {
            return true;
        }
        if (rp->bad[mid] < owner) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return false;
}

/* One reverse-map record: kept when a bad inode owns it. */
static int collect_record(void *self, uint32_t agno, const struct xfs_rmap_rec *r) {
    struct xfs_rp *rp = self;
    if (r->owner >= XFS_RMAP_OWN_MIN || !is_bad(rp, r->owner)) {
        return KERR_OK;
    }
    if (rp->next >= rp->ext_cap) {
        rp->r->arena_needed = rp->o->arena_bytes + 1024u * sizeof(struct xfs_rp_extent);
        return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold the bad inodes' extents");
    }
    rp->ext[rp->next++] = (struct xfs_rp_extent){.owner = r->owner, .offset = r->offset,
                                                 .agno = agno, .start = r->start,
                                                 .count = r->count};
    return KERR_OK;
}

static int collect_all(struct xfs_rp *rp) {
    int rc = KERR_OK;
    if (!rp->fs->has_rmapbt) {
        return xfs_rp_refuse(rp, KERR_NOTSUP,
                             "a bad inode's blocks are found only through a reverse map");
    }
    for (uint32_t agno = 0; rc == KERR_OK && agno < rp->fs->agcount; agno++) {
        rc = xfs_rp_rmap_each(rp, agno, collect_record, rp);
    }
    return rc == KERR_OK || rp->r->refused != NULL
               ? rc
               : xfs_rp_refuse(rp, rc, "a reverse map does not hold together (R5)");
}

/* Gives one collected record back. `noinline`: the inode it stands up for
 * `xfs_free_data` is the largest thing this code puts on a stack. */
__attribute__((noinline)) static int give_back(struct xfs *fs, const struct xfs_rp_extent *e) {
    uint64_t fsb = ((uint64_t)e->agno << fs->agblklog) | e->start;
    bool data = (e->offset & (XFS_RMAP_OFF_ATTR | XFS_RMAP_OFF_BMBT)) == 0;
    if (data && fs->has_reflink) {
        /* Whether it was shared is in the reference-count tree, not in the
         * inode: asking as a sharer frees only what nobody else holds. */
        struct xfs_inode owner = {.ino = e->owner, .shares_blocks = true};
        return xfs_free_data(fs, &owner, fsb, e->count, e->offset);
    }
    return xfs_free_owned(fs, fsb, e->count, e->owner, e->offset);
}

int xfs_rp_free_inode(struct xfs_rp *rp, uint64_t ino) {
    struct xfs *fs = rp->fs;
    uint64_t agino = ino & (((uint64_t)1 << (fs->agblklog + fs->inopblog)) - 1u);
    uint64_t slot;
    int rc = xfs_inobt_release(fs, xfs_fsb_ag(fs, ino >> fs->inopblog), (uint32_t)agino);
    rc = rc != KERR_OK ? rc : xfs_count_inodes_free(fs, 1);
    rc = rc != KERR_OK ? rc : xfs_inode_clear(fs, ino);
    if (rc == KERR_OK && xfs_rp_slot_of(rp, ino, &slot)) {
        rp->state[slot] = RP_CLEARED;
    }
    return rc;
}

/* Free inodes that were not inodes, rewritten as free ones. */
static int reset_free(struct xfs_rp *rp) {
    int rc = KERR_OK;
    for (uint64_t s = 0; rc == KERR_OK && s < xfs_rp_slots(rp); s++) {
        if ((rp->state[s] & RP_RESET) != 0) {
            rc = xfs_inode_clear(rp->fs, xfs_rp_ino(rp, s));
            rp->state[s] &= (uint8_t)~RP_RESET;
        }
    }
    return rc;
}

/* The writes: every collected record given back, every bad inode freed,
 * every false free inode rewritten. */
static int clear_all(struct xfs_rp *rp) {
    int rc = xfs_rp_will_write(rp);
    for (uint32_t i = 0; rc == KERR_OK && i < rp->next; i++) {
        rc = rp->ext[i].keep ? KERR_OK : give_back(rp->fs, &rp->ext[i]);
    }
    for (uint32_t i = 0; rc == KERR_OK && i < rp->nbad; i++) {
        /* a file to recover stays allocated until its data has a new owner */
        rc = rp->fate[i] == RP_FATE_FILE ? KERR_OK : xfs_rp_free_inode(rp, rp->bad[i]);
    }
    rc = rc != KERR_OK ? rc : reset_free(rp);
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "giving a bad inode's space back failed")
               : rc;
}

int xfs_rp_clear(struct xfs_rp *rp) {
    int rc = rp->nbad == 0 ? KERR_OK : collect_all(rp);
    rc = rc != KERR_OK || rp->nbad == 0 ? rc : xfs_rp_plan(rp);
    if (rc != KERR_OK && rp->r->refused == NULL) {
        rc = xfs_rp_refuse(rp, rc, "the bad inodes' blocks could not be judged");
    }
    for (uint32_t i = 0; rc == KERR_OK && i < rp->nbad; i++) {
        if (rp->fate[i] == RP_FATE_DIR) {
            xfs_rp_salvage(rp, rp->bad[i]);
        }
    }
    if (rc != KERR_OK || rp->o->check_only ||
        (rp->nbad == 0 && rp->r->free_inodes_reset == 0)) {
        return rc;
    }
    return clear_all(rp);
}
