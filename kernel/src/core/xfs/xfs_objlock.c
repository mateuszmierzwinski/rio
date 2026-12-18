/* The object locks below the volume lock: groups and inodes (xfs.h, "the
 * volume lock"). Here: the stripes, the order and its checker. */
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"

static uint64_t order_violations;

uint64_t xfs_lock_order_violations(void) {
    return order_violations;
}

/* The stripes, initialised the first time any is taken, with the volume
 * lock's own way of waiting. */
static void make_stripes(struct xfs *fs) {
    struct xfs_scratch *s = xfs_scratch_of(fs);
    if (s->objlocks_ready) {
        return;
    }
    for (uint32_t i = 0; i < XFS_GROUP_STRIPES; i++) {
        rwlock_init(&s->group_locks[i], fs->lock->sleep);
    }
    for (uint32_t i = 0; i < XFS_INODE_STRIPES; i++) {
        rwlock_init(&s->inode_locks[i], fs->lock->sleep);
    }
    s->objlocks_ready = true;
}

/* Where `rank` already is in `h`, or XFS_HELD_MAX. */
static uint32_t held_at(const struct xfs_held *h, uint32_t rank) {
    for (uint32_t i = 0; i < h->n; i++) {
        if (h->rank[i] == rank) {
            return i;
        }
    }
    return XFS_HELD_MAX;
}

/* Why `rank` may not be taken now (KERR_DEADLK, counted), or KERR_OK. The
 * volume lock must be held, and the rank must be past everything held. */
static int refusal(const struct xfs *fs, const struct xfs_held *h, uint32_t rank) {
    bool in_order = h->n == 0 || rank > h->rank[h->n - 1u];
    if (xfs_lock_held(fs) && in_order) {
        return KERR_OK;
    }
    order_violations++;
    return KERR_DEADLK;
}

/* Takes `l` at `rank` into `h`: a stripe already held in a mode that covers
 * this one is not taken again; an upgrade is refused (and counted); a lock
 * the caller holds exclusive in another set (a repair's object, read by the
 * repair's own lookups) is passed through. */
static int take(struct xfs *fs, struct xfs_held *h, struct rwlock *l, uint32_t rank,
                bool exclusive) {
    uint32_t at = held_at(h, rank);
    int rc;
    if (rwlock_mine(l)) {
        return KERR_OK; /* its exclusive holder, reading through: not taken again */
    }
    if (at != XFS_HELD_MAX) {
        order_violations += exclusive && !h->exclusive[at] ? 1u : 0u;
        return exclusive && !h->exclusive[at] ? KERR_DEADLK : KERR_OK;
    }
    rc = h->n < XFS_HELD_MAX ? refusal(fs, h, rank) : KERR_NOSPC;
    if (rc != KERR_OK) {
        return rc;
    }
    if (exclusive) {
        rwlock_take_exclusive(l);
    } else {
        rwlock_take_shared(l);
    }
    h->lock[h->n] = l;
    h->exclusive[h->n] = exclusive;
    h->rank[h->n++] = rank;
    return KERR_OK;
}

int xfs_group_enter(struct xfs *fs, struct xfs_held *h, uint32_t agno, bool exclusive) {
    uint32_t stripe = agno % XFS_GROUP_STRIPES;
    if (fs->lock == NULL) {
        return KERR_OK;
    }
    make_stripes(fs);
    return take(fs, h, &xfs_scratch_of(fs)->group_locks[stripe], stripe, exclusive);
}

/* Inode stripes rank after every group stripe. */
int xfs_inode_enter(struct xfs *fs, struct xfs_held *h, uint64_t ino, bool exclusive) {
    uint32_t stripe = (uint32_t)(ino % XFS_INODE_STRIPES);
    if (fs->lock == NULL) {
        return KERR_OK;
    }
    make_stripes(fs);
    return take(fs, h, &xfs_scratch_of(fs)->inode_locks[stripe], XFS_GROUP_STRIPES + stripe,
                exclusive);
}

void xfs_held_leave(struct xfs_held *h) {
    while (h->n > 0) {
        h->n--;
        if (h->exclusive[h->n]) {
            rwlock_give_exclusive(h->lock[h->n]);
        } else {
            rwlock_give_shared(h->lock[h->n]);
        }
    }
}
