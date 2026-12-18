/* Repair, R4: what a bad directory held, read from its blocks.
 *
 * The board's case: `/var/lib/binnacle`'s inode is no longer an inode, but
 * its data blocks are where they were, and the reverse map still says they
 * are its. A block among them that calls itself a directory data block (the
 * `XDB3`/`XDD3` magics) and names this inode as its owner is read for its
 * entries, and every inode an entry names that is still sound is marked
 * salvaged and counted.
 *
 * **The names themselves are not needed to save the files.** Once the
 * directory is cleared, nothing names its children, and the links pass puts
 * every unnamed inode into `/lost+found` under its number — which also
 * covers a shortform directory, whose entries were in the inode that is
 * gone. This pass is the evidence: it says which of those inodes came from
 * a directory that died, and how many of its entries survived. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#define RP_NAMES_SHOWN 200u /* salvaged names printed per repair; the rest are counted */

/* Prints what a dead directory's entry named — the only place its name is
 * still known — up to `RP_NAMES_SHOWN` of them. */
static void show_name(struct xfs_rp *rp, const struct xfs_dirent *e, uint8_t kind) {
    const char *what = kind == RP_FILE  ? "sound"
                       : kind == RP_DIR ? "a sound directory"
                       : kind == RP_BAD ? "bad too"
                                        : "not in use";
    if (rp->names_shown++ < RP_NAMES_SHOWN) {
        kprintf("xfs: repair:   it named '%.*s': inode %llu, %s\n", (int)e->name_len, e->name,
                (unsigned long long)e->ino, what);
    } else if (rp->names_shown == RP_NAMES_SHOWN + 1u) {
        kprintf("xfs: repair:   (more names: not listed)\n");
    }
}

/* One entry of a dead directory's block: shown, its inode marked when sound. */
static int mark_child(void *self, const struct xfs_dirent *e) {
    struct xfs_rp *rp = self;
    uint64_t slot;
    uint8_t kind;
    if ((e->name_len == 1u && e->name[0] == '.') ||
        (e->name_len == 2u && e->name[0] == '.' && e->name[1] == '.')) {
        return KERR_OK;
    }
    kind = xfs_rp_slot_of(rp, e->ino, &slot) ? xfs_rp_kind(rp, slot) : RP_HOLE;
    show_name(rp, e, kind);
    if (kind == RP_HOLE) {
        return KERR_OK;
    }
    if ((kind == RP_FILE || kind == RP_DIR) && (rp->state[slot] & RP_SALVAGED) == 0) {
        rp->state[slot] |= RP_SALVAGED;
        rp->r->entries_salvaged++;
    }
    return KERR_OK;
}

/* Gathers the directory block starting at `fsb` into `fs->dirblock`. */
static int gather(struct xfs *fs, uint64_t fsb) {
    for (uint32_t i = 0; i < fs->dirblocks; i++) {
        struct bbuf *b;
        int rc = bcache_get(fs->cache, xfs_fsb_to_block(fs, fsb + i), &b);
        if (rc != KERR_OK) {
            return rc;
        }
        xfs_copy_bytes(fs->dirblock + (uint64_t)i * fs->blocksize, b->data, fs->blocksize);
        bcache_put(fs->cache, b);
    }
    return KERR_OK;
}

/* Whether the gathered block is a directory data block of inode `ino`. The
 * checksum is not asked: a block torn with its inode would still name its
 * children, and each child is judged on its own inode anyway. */
static bool is_data_block_of(const struct xfs *fs, uint64_t ino) {
    uint32_t magic = xfs_be32(fs->dirblock + XFS_DIR3_HDR_MAGIC);
    return (magic == xfs_magic_for(fs, XFS_BLK_DIR_BLOCK) ||
            magic == xfs_magic_for(fs, XFS_BLK_DIR_DATA)) &&
           xfs_be64(fs->dirblock + XFS_DIR3_HDR_OWNER) == ino;
}

/* The data-fork blocks of one record that start a directory block below
 * the leaf space; true when any of them was one. */
static bool read_record(struct xfs_rp *rp, const struct xfs_rp_extent *e) {
    struct xfs *fs = rp->fs;
    uint64_t logical = e->offset & XFS_RMAP_OFF_MASK;
    bool found = false;
    for (uint32_t k = 0; k + fs->dirblocks <= e->count && logical + k < fs->dir_leaf_block; k++) {
        uint64_t fsb = (((uint64_t)e->agno << fs->agblklog) | e->start) + k;
        if ((logical + k) % fs->dirblocks != 0 || gather(fs, fsb) != KERR_OK ||
            !is_data_block_of(fs, e->owner)) {
            continue;
        }
        found = true;
        (void)xfs_dir_block_entries(fs, fs->dirblock, mark_child, rp); /* stops at damage */
    }
    return found;
}

/* Whether a record is part of this inode's data fork, unflagged. */
static bool data_record_of(const struct xfs_rp_extent *e, uint64_t ino) {
    return e->owner == ino &&
           (e->offset & (XFS_RMAP_OFF_ATTR | XFS_RMAP_OFF_BMBT | XFS_RMAP_OFF_UNWRITTEN)) == 0;
}

/* Whether the inode's logical block 0 is a directory block of its own: a
 * file's first block is not read past, so a large file costs one read. */
static bool first_block_is_dir(struct xfs_rp *rp, uint64_t ino) {
    struct xfs *fs = rp->fs;
    for (uint32_t i = 0; i < rp->next; i++) {
        const struct xfs_rp_extent *e = &rp->ext[i];
        if (data_record_of(e, ino) && (e->offset & XFS_RMAP_OFF_MASK) == 0) {
            uint64_t fsb = ((uint64_t)e->agno << fs->agblklog) | e->start;
            return e->count >= fs->dirblocks && gather(fs, fsb) == KERR_OK &&
                   is_data_block_of(fs, ino);
        }
    }
    return false;
}

void xfs_rp_salvage(struct xfs_rp *rp, uint64_t ino) {
    bool any = false;
    if (!first_block_is_dir(rp, ino)) {
        return;
    }
    for (uint32_t i = 0; i < rp->next; i++) {
        if (data_record_of(&rp->ext[i], ino)) {
            any = read_record(rp, &rp->ext[i]) || any;
        }
    }
    rp->r->dirs_salvaged += any ? 1u : 0u;
}
