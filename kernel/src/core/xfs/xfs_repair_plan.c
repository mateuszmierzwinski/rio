/* Repair, R3: what becomes of each bad inode, decided before anything is
 * written.
 *
 * **A bad inode's core is garbage, so its type cannot be read from it.**
 * What survives is its blocks, and the reverse map still says they are its.
 * So the type is read from them: the inode's first written data block (the
 * lowest file offset the map gives it) is looked at, and
 *
 *   - a directory block that names this inode as its owner (`XDB3`, `XDD3`,
 *     `XDF3`, or the da-tree's leaf and node magics) makes it a directory:
 *     salvaged for its entries (xfs_repair_salvage.c), then its blocks freed,
 *     as before;
 *   - **anything else makes it a file whose data is recovered**: a new
 *     regular file `/lost+found/<ino>.recovered` is given exactly the data
 *     blocks the map lists for it, at the offsets the map gives — holes stay
 *     holes — and the blocks are never freed (xfs_repair_recover.c). A
 *     directory block that names another owner, a read that fails, a block
 *     of anything this cannot recognise: all of these are "anything else",
 *     because **a repair must never destroy data it is unsure about**;
 *   - an inode owning no data block at all (an empty file, a symlink or
 *     directory held in the inode) is just cleared.
 *
 * Fork b-tree and attribute blocks are freed in every case: the new file
 * gets a fork of its own and no attributes.
 *
 * Everything that could make the recovery impossible — two records for one
 * offset, more extents than one map holds — is found here, while nothing
 * has been written, and refuses the repair. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

/* Sorting order: owner, then data before fork and attribute blocks, then
 * file offset. */
static bool before(const void *pa, const void *pb) {
    const struct xfs_rp_extent *a = pa, *b = pb;
    bool ad = xfs_rp_is_data(a), bd = xfs_rp_is_data(b);
    if (a->owner != b->owner) {
        return a->owner < b->owner;
    }
    if (ad != bd) {
        return ad;
    }
    return (a->offset & XFS_RMAP_OFF_MASK) < (b->offset & XFS_RMAP_OFF_MASK);
}

void xfs_rp_records_of(const struct xfs_rp *rp, uint64_t ino, uint32_t *first, uint32_t *end) {
    uint32_t lo = 0, hi = rp->next;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (rp->ext[mid].owner < ino) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    *first = lo;
    while (lo < rp->next && rp->ext[lo].owner == ino) {
        lo++;
    }
    *end = lo;
}

/* Whether a block's header says it is a directory block of inode `ino`. */
static bool is_dir_block_of(const struct xfs *fs, const uint8_t *b, uint64_t ino) {
    uint32_t m32 = xfs_be32(b);
    uint16_t m16 = xfs_be16(b + XFS_DA3_MAGIC_OFF);
    if (m32 == xfs_magic_for(fs, XFS_BLK_DIR_BLOCK) || m32 == xfs_magic_for(fs, XFS_BLK_DIR_DATA) ||
        m32 == XFS_DIR3_FREE_MAGIC) {
        return xfs_be64(b + XFS_DIR3_HDR_OWNER) == ino;
    }
    if (m16 == XFS_DIR3_LEAF1_MAGIC || m16 == XFS_DIR3_LEAFN_MAGIC || m16 == XFS_DA3_NODE_MAGIC) {
        return xfs_be64(b + XFS_DA3_OWNER_OFF) == ino;
    }
    return false;
}

/* The fate of one bad inode, from its first written data block. */
static uint8_t classify(struct xfs_rp *rp, uint64_t ino, uint32_t first, uint32_t end) {
    struct xfs *fs = rp->fs;
    struct bbuf *b;
    bool dir;
    if (first == end || !xfs_rp_is_data(&rp->ext[first])) {
        return RP_FATE_CLEAR;
    }
    for (uint32_t i = first; i < end && xfs_rp_is_data(&rp->ext[i]); i++) {
        if ((rp->ext[i].offset & XFS_RMAP_OFF_UNWRITTEN) != 0) {
            continue; /* never written: what it holds says nothing */
        }
        if (bcache_get(fs->cache, xfs_fsb_to_block(fs, xfs_rp_fsb(fs, &rp->ext[i])), &b) !=
            KERR_OK) {
            return RP_FATE_FILE; /* unreadable: ambiguous, so kept */
        }
        dir = is_dir_block_of(fs, b->data, ino);
        bcache_put(fs->cache, b);
        return dir ? RP_FATE_DIR : RP_FATE_FILE;
    }
    return RP_FATE_FILE; /* only unwritten extents: kept as they are */
}

/* What one bad inode owns, counted for its report line. */
struct owned {
    uint32_t data, other;
    uint64_t data_blocks, other_blocks;
    uint64_t end;   /* past the last written data block, in blocks */
    uint64_t pieces; /* extents a map would need, before joining */
    bool shared;
};

/* Counts the records of one inode; false when two data records overlap. */
static bool count_owned(struct xfs_rp *rp, uint32_t first, uint32_t end, struct owned *o) {
    uint64_t next_free = 0;
    *o = (struct owned){0};
    for (uint32_t i = first; i < end; i++) {
        const struct xfs_rp_extent *e = &rp->ext[i];
        uint64_t logical = e->offset & XFS_RMAP_OFF_MASK;
        if (!xfs_rp_is_data(e)) {
            o->other++;
            o->other_blocks += e->count;
            continue;
        }
        if (o->data > 0 && logical < next_free) {
            return false;
        }
        next_free = logical + e->count;
        o->data++;
        o->data_blocks += e->count;
        o->pieces += (e->count + XFS_MAX_EXTLEN - 1u) / XFS_MAX_EXTLEN;
        o->end = (e->offset & XFS_RMAP_OFF_UNWRITTEN) == 0 ? next_free : o->end;
    }
    return true;
}

/* A file's data records marked kept, each asked whether it is shared — of a
 * group whose trees can be read: a damaged one is asked once it is rebuilt
 * (check-only never gets that far, and reports it unshared). */
static int keep_data(struct xfs_rp *rp, uint32_t first, uint32_t end, struct owned *o) {
    int rc = KERR_OK;
    for (uint32_t i = first; rc == KERR_OK && i < end && xfs_rp_is_data(&rp->ext[i]); i++) {
        struct xfs_rp_extent *e = &rp->ext[i];
        bool shared = false;
        rc = xfs_rp_group_trusted(rp, e->agno)
                 ? xfs_refcount_any_shared(rp->fs, xfs_rp_fsb(rp->fs, e), e->count, &shared)
                 : KERR_OK;
        e->keep = true;
        e->shared = shared;
        o->shared = o->shared || shared;
    }
    return rc;
}

static const char *fate_words(const struct xfs_rp *rp, uint8_t fate) {
    if (fate == RP_FATE_DIR) {
        return "a directory: its blocks are read for names, then freed";
    }
    if (fate == RP_FATE_CLEAR) {
        return "owns no data blocks: cleared";
    }
    return rp->o->check_only ? "file data: would be recovered" : "file data: to be recovered";
}

/* The report line of one bad inode: what it owns and what becomes of it. */
static void report_inode(const struct xfs_rp *rp, uint64_t ino, uint8_t fate,
                         const struct owned *o) {
    kprintf("xfs: repair: inode %llu: %u data extent(s), %llu block(s); %u fork/attribute "
            "extent(s), %llu block(s); %s\n",
            (unsigned long long)ino, o->data, (unsigned long long)o->data_blocks, o->other,
            (unsigned long long)o->other_blocks, fate_words(rp, fate));
    if (fate == RP_FATE_FILE) {
        kprintf("xfs: repair:   as /lost+found/%llu.recovered, %llu bytes (its true size is "
                "lost with the inode: rounded up to whole blocks)%s\n",
                (unsigned long long)ino, (unsigned long long)(o->end * rp->fs->blocksize),
                o->shared ? ", sharing blocks with another file" : "");
    }
}

/* Every record counted as freed or as recovered. */
static void count_fates(struct xfs_rp *rp) {
    for (uint32_t i = 0; i < rp->next; i++) {
        if (rp->ext[i].keep) {
            rp->r->blocks_recovered += rp->ext[i].count;
        } else {
            rp->r->extents_freed++;
            rp->r->blocks_freed += rp->ext[i].count;
        }
    }
}

/* One bad inode's fate decided, its data marked kept when a file's. */
static int plan_one(struct xfs_rp *rp, uint32_t idx) {
    uint64_t ino = rp->bad[idx];
    uint32_t first, end;
    struct owned o;
    int rc = KERR_OK;
    xfs_rp_records_of(rp, ino, &first, &end);
    if (!count_owned(rp, first, end, &o)) {
        kprintf("xfs: repair: inode %llu: the reverse map gives it two blocks for one offset\n",
                (unsigned long long)ino);
        return xfs_rp_refuse(rp, KERR_NOTSUP, "a bad inode's reverse map overlaps itself (R5)");
    }
    rp->fate[idx] = classify(rp, ino, first, end);
    if (rp->fate[idx] == RP_FATE_FILE && o.pieces > XFS_FORK_MAP_MAX) {
        return xfs_rp_refuse(rp, KERR_NOTSUP, "a file to recover has more extents than a map holds");
    }
    if (rp->fate[idx] == RP_FATE_FILE) {
        rc = keep_data(rp, first, end, &o);
        rp->r->files_recovered++;
    }
    report_inode(rp, ino, rp->fate[idx], &o);
    return rc;
}

int xfs_rp_plan(struct xfs_rp *rp) {
    int rc = KERR_OK;
    xfs_rp_sort(rp->ext, rp->next, sizeof *rp->ext, before); /* the board's can number thousands */
    for (uint32_t i = 0; rc == KERR_OK && i < rp->nbad; i++) {
        rc = plan_one(rp, i);
    }
    count_fates(rp);
    return rc;
}
