/* Repair, R2/R5: a group's six trees, named once.
 *
 * The header pass walks every tree a group has to see whether it holds
 * together, and the rebuild lays every one of them out again; both need the
 * same three things per tree — whether this filesystem has it, the ops its
 * writer uses, and the magic its blocks carry here — so they are kept in one
 * table rather than asked of each tree's file twice. */
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#include <stddef.h>

/* One tree: its name in the report, and the block kind whose magic it
 * carries (`XFS_BLK_KINDS` when its ops name the magic themselves). */
struct tree_desc {
    const char *name;
    enum xfs_blk kind;
};

static const struct tree_desc trees[RP_TREES] = {
    [RP_TREE_BNO] = {"by-block free-space tree", XFS_BLK_BNOBT},
    [RP_TREE_CNT] = {"by-size free-space tree", XFS_BLK_CNTBT},
    [RP_TREE_RMAP] = {"reverse-map tree", XFS_BLK_KINDS},
    [RP_TREE_REFC] = {"reference-count tree", XFS_BLK_KINDS},
    [RP_TREE_INO] = {"inode tree", XFS_BLK_INOBT},
    [RP_TREE_FINO] = {"free-inode tree", XFS_BLK_FINOBT},
};

static const struct xfs_btree_ops *ops_of(enum xfs_rp_tree t) {
    switch (t) {
    case RP_TREE_BNO: return xfs_alloc_tree_ops(false);
    case RP_TREE_CNT: return xfs_alloc_tree_ops(true);
    case RP_TREE_RMAP: return xfs_rmap_tree_ops();
    case RP_TREE_REFC: return xfs_refcount_tree_ops();
    case RP_TREE_INO: return xfs_inobt_tree_ops(false);
    default: return xfs_inobt_tree_ops(true);
    }
}

const char *xfs_rp_tree_name(enum xfs_rp_tree t) {
    return trees[t].name;
}

bool xfs_rp_tree_present(const struct xfs *fs, enum xfs_rp_tree t) {
    switch (t) {
    case RP_TREE_RMAP: return fs->has_rmapbt;
    case RP_TREE_REFC: return fs->has_reflink;
    case RP_TREE_FINO: return fs->has_finobt;
    default: return true;
    }
}

void xfs_rp_tree_cursor(struct xfs *fs, enum xfs_rp_tree t, uint32_t agno,
                        struct xfs_btree_cur *cur) {
    const struct xfs_btree_ops *ops = ops_of(t);
    *cur = (struct xfs_btree_cur){.fs = fs, .ops = ops, .agno = agno, .magic = ops->magic};
    if (trees[t].kind != XFS_BLK_KINDS) {
        cur->magic = xfs_magic_for(fs, trees[t].kind);
    }
}

static int count_one(void *self, const uint8_t *rec) {
    (void)rec;
    (*(uint64_t *)self)++;
    return KERR_OK;
}

int xfs_rp_tree_open(struct xfs *fs, enum xfs_rp_tree t, uint32_t agno,
                     struct xfs_btree_cur *cur) {
    uint32_t magic;
    int rc;
    xfs_rp_tree_cursor(fs, t, agno, cur);
    magic = cur->magic;
    rc = xfs_btree_open(cur, fs, cur->ops, agno); /* which sets the ops' own magic */
    cur->magic = magic;
    return rc;
}

int xfs_rp_tree_walk(struct xfs *fs, enum xfs_rp_tree t, uint32_t agno, uint64_t *records) {
    struct xfs_btree_cur cur;
    int rc = xfs_rp_tree_open(fs, t, agno, &cur);
    *records = 0;
    return rc != KERR_OK ? rc : xfs_btree_each(&cur, count_one, records);
}
