/* Repair, R3 (first half): the inode table.
 *
 * Every chunk the inode b-trees hold, in inode order, and for every inode in
 * it a state byte: a hole (sparse chunks), free, a sound file or directory,
 * or bad. An allocated inode is bad when it is not inode `ino` of this
 * filesystem (`xfs_dinode_verify`: magic, version, number, checksum, UUID)
 * or its shape is impossible (`xfs_dinode_shape_fault`). A free inode that
 * is not an inode is marked to be rewritten as a free one: Linux checks
 * those too.
 *
 * **Two walks of each inode b-tree**: one to count the chunks, so the table
 * is carved from the arena at its exact size, and one to fill it. The table
 * is about three bytes an inode; the board's 120 GB root holds well under a
 * million inodes, so a few MiB. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#define RP_BAD_MAX 1024u /* more bad inodes than this is not damage, it is a misreading */
#define RP_EXT_MIN 64u   /* the fewest reverse-map records the arena must leave room for */
#define RP_EXT_MAX (1u << 20) /* and the most it takes: 32 MiB of records, zeroed per run */
#define RP_SHOWN_INODES 32u /* damaged blocks and inodes printed in full, together */

static int count_one(void *self, const uint8_t *rec) {
    (void)rec;
    (*(uint64_t *)self)++;
    return KERR_OK;
}

/* How many chunks the inode b-trees hold, over every group. */
static int count_chunks(struct xfs_rp *rp, uint64_t *n) {
    int rc = KERR_OK;
    *n = 0;
    for (uint32_t agno = 0; rc == KERR_OK && agno < rp->fs->agcount; agno++) {
        rc = xfs_rp_inobt_each(rp, agno, count_one, n);
    }
    return rc;
}

/* The table and the lists, carved at their sizes from the arena; what it
 * would have needed when it cannot. */
static int carve_table(struct xfs_rp *rp, uint64_t chunks) {
    uint64_t slots = chunks * XFS_INODES_PER_CHUNK;
    uint64_t ext_bytes = RP_EXT_MIN * sizeof(struct xfs_rp_extent);
    uint64_t need = chunks * 8u + slots * 3u + RP_BAD_MAX * 9u + ext_bytes + 64u;
    if (chunks > 0xffffffffu / XFS_INODES_PER_CHUNK || need > rp->arena_left) {
        rp->r->arena_needed = need;
        return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold the inode table");
    }
    rp->chunk = xfs_rp_carve(rp, chunks * 8u);
    rp->state = xfs_rp_carve(rp, slots);
    rp->refs = xfs_rp_carve(rp, slots * 2u);
    rp->bad = xfs_rp_carve(rp, RP_BAD_MAX * 8u);
    rp->fate = xfs_rp_carve(rp, RP_BAD_MAX);
    rp->chunk_cap = (uint32_t)chunks;
    rp->bad_cap = RP_BAD_MAX;
    rp->ext_cap = (uint32_t)(rp->arena_left / sizeof(struct xfs_rp_extent) > RP_EXT_MAX
                                 ? RP_EXT_MAX
                                 : rp->arena_left / sizeof(struct xfs_rp_extent));
    rp->ext = xfs_rp_carve(rp, (uint64_t)rp->ext_cap * sizeof(struct xfs_rp_extent));
    return KERR_OK;
}

/* A free inode: sound, or to be rewritten as one. */
static uint8_t judge_free(struct xfs_rp *rp, const uint8_t *di, uint64_t ino) {
    if (xfs_dinode_verify(rp->fs, di, ino) == KERR_OK) {
        return RP_FREE;
    }
    rp->r->free_inodes_reset++;
    return RP_FREE | RP_RESET;
}

/* What a bad inode holds instead, the first few times (xfs_repair_diag.c). */
static void show_bad(struct xfs_rp *rp, const uint8_t *di, uint64_t ino) {
    if (rp->shown < RP_SHOWN_INODES) {
        rp->shown++;
        xfs_rp_show("bad inode", (unsigned long long)ino, di, rp->fs->inodesize);
    }
}

/* An allocated inode: sound (a file or a directory, with its link count's
 * two cases that need no re-read later) or bad, and listed. */
static uint8_t judge_used(struct xfs_rp *rp, const uint8_t *di, uint64_t ino) {
    const char *why = xfs_dinode_verify(rp->fs, di, ino) != KERR_OK ? "not an inode"
                      : xfs_be16(di + XFS_DI_MODE) == 0           ? "allocated with no mode"
                                                                    : xfs_dinode_shape_fault(rp->fs, di);
    uint32_t nlink;
    rp->r->inodes_checked++;
    if (why != NULL) {
        kprintf("xfs: repair: inode %llu is bad: %s\n", (unsigned long long)ino, why);
        show_bad(rp, di, ino);
        rp->r->inodes_bad++;
        if (rp->nbad < rp->bad_cap) {
            rp->bad[rp->nbad] = ino;
        }
        rp->nbad++;
        return RP_BAD;
    }
    nlink = xfs_be32(di + XFS_DI_NLINK);
    return (uint8_t)(((xfs_be16(di + XFS_DI_MODE) & 0170000u) == 0040000u ? RP_DIR : RP_FILE) |
                     (nlink == 1u ? RP_NLINK1 : 0u) | (nlink == 0u ? RP_NLINK0 : 0u));
}

/* One inode's state, read from its block. */
static int judge_inode(struct xfs_rp *rp, uint64_t ino, bool free, uint8_t *state) {
    struct bbuf *b;
    uint64_t block;
    uint32_t boffset;
    int rc;
    xfs_inode_place(rp->fs, ino, &block, &boffset);
    rc = bcache_get(rp->fs->cache, block, &b);
    if (rc != KERR_OK) {
        return rc;
    }
    *state = free ? judge_free(rp, b->data + boffset, ino) : judge_used(rp, b->data + boffset, ino);
    bcache_put(rp->fs->cache, b);
    return KERR_OK;
}

/* What the table fill carries through one group's inode b-tree. */
struct fill {
    struct xfs_rp *rp;
    uint32_t agno;
};

/* Whether a chunk record's inodes all lie inside the group. */
static bool chunk_in_group(const struct xfs *fs, uint32_t agno, uint32_t startino) {
    uint64_t last_block = ((uint64_t)startino + XFS_INODES_PER_CHUNK - 1u) >> fs->inopblog;
    return last_block < xfs_rp_group_length(fs, agno);
}

/* One chunk record: its place in the table, and every inode in it judged. */
static int fill_chunk(void *self, const uint8_t *rec) {
    struct fill *f = self;
    struct xfs_rp *rp = f->rp;
    uint32_t startino = xfs_be32(rec + XFS_INOBT_REC_STARTINO);
    uint64_t first = ((uint64_t)f->agno << (rp->fs->agblklog + rp->fs->inopblog)) | startino;
    uint64_t holes = xfs_inobt_holes(rp->fs, rec), free = xfs_be64(rec + XFS_INOBT_REC_FREE);
    uint8_t *state = rp->state + (uint64_t)rp->nchunks * XFS_INODES_PER_CHUNK;
    int rc = KERR_OK;
    if (rp->nchunks >= rp->chunk_cap || !chunk_in_group(rp->fs, f->agno, startino) ||
        (rp->nchunks > 0 && first < rp->chunk[rp->nchunks - 1u] + XFS_INODES_PER_CHUNK)) {
        return xfs_rp_refuse(rp, KERR_NOTSUP, "an inode b-tree record is impossible (R5)");
    }
    rp->chunk[rp->nchunks++] = first;
    for (uint32_t i = 0; rc == KERR_OK && i < XFS_INODES_PER_CHUNK; i++) {
        bool hole = (holes >> i) & 1u;
        rc = hole ? KERR_OK : judge_inode(rp, first + i, (free >> i) & 1u, &state[i]);
    }
    return rc;
}

/* The root and the files the superblock names must be sound: a bad one
 * needs a new one made, which is beyond a targeted repair. */
static int root_sound(struct xfs_rp *rp) {
    uint64_t slot;
    if (!xfs_rp_slot_of(rp, rp->fs->rootino, &slot) || xfs_rp_kind(rp, slot) != RP_DIR) {
        return xfs_rp_refuse(rp, KERR_NOTSUP, "the root directory is bad (R5)");
    }
    return rp->nbad > rp->bad_cap
               ? xfs_rp_refuse(rp, KERR_NOTSUP, "too many bad inodes to be damage")
               : KERR_OK;
}

int xfs_rp_scan(struct xfs_rp *rp) {
    uint64_t chunks;
    int rc = count_chunks(rp, &chunks);
    if (rc != KERR_OK) {
        return xfs_rp_refuse(rp, rc, "an inode b-tree does not hold together (R5)");
    }
    rc = carve_table(rp, chunks);
    for (uint32_t agno = 0; rc == KERR_OK && agno < rp->fs->agcount; agno++) {
        struct fill f = {rp, agno};
        rc = xfs_rp_inobt_each(rp, agno, fill_chunk, &f);
        xfs_rp_tell(100u + (agno + 1u) * 500u / rp->fs->agcount, "Checking inodes");
    }
    rp->r->chunks = rp->nchunks;
    if (rc == KERR_OK && rp->nchunks != chunks) {
        rc = xfs_rp_refuse(rp, KERR_IO, "the inode b-trees changed under the scan");
    }
    return rc != KERR_OK ? rc : root_sound(rp);
}

bool xfs_rp_slot_of(const struct xfs_rp *rp, uint64_t ino, uint64_t *slot) {
    uint32_t lo = 0, hi = rp->nchunks;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (rp->chunk[mid] <= ino) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (lo == 0 || ino - rp->chunk[lo - 1u] >= XFS_INODES_PER_CHUNK) {
        return false;
    }
    *slot = (uint64_t)(lo - 1u) * XFS_INODES_PER_CHUNK + (ino - rp->chunk[lo - 1u]);
    return true;
}
