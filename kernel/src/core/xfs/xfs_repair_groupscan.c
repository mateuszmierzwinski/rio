/* Repair, R5: a damaged group read end to end for what it still holds.
 *
 * When a group's AGI cannot be believed, its inode chunks are not lost —
 * only the tree that listed them is. Every inode carries its own number,
 * the filesystem's UUID and a checksum, so a block holding an inode that is
 * *that* inode of *this* filesystem is an inode block wherever it is found.
 * The same holds for the reverse map when the AGF is gone: its blocks name
 * their group and the filesystem, so they can be found without the root the
 * AGF recorded. One sequential pass over the group finds both, in runs of
 * blocks read straight from the device (`RP_SCAN_RUN`): the board's group is
 * 3.9 million blocks (15 GiB), about 46 s at the link's 337 MB/s.
 *
 * **Reads only, and only before anything is written** — the device is read
 * past the cache, which holds nothing dirty yet (the repair writes nothing
 * before the rebuild). Nothing here decides; xfs_repair_evidence.c weighs
 * what is found. */
#include "core/bcache.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#include <stddef.h>

#define RP_SCAN_BYTES (256u * 1024u) /* one device read: 64 blocks of 4 KiB */
#define RP_ROOTS_MAX  16u            /* candidate reverse-map roots kept */

/* Whether `di` is inode `ino` of this filesystem — quietly: most blocks of
 * a group are not inodes, and saying so for each would drown the log. */
static bool inode_here(const struct xfs *fs, const uint8_t *di, uint64_t ino) {
    return xfs_be16(di + XFS_DI_MAGIC) == XFS_DINODE_MAGIC &&
           di[XFS_DI_VERSION] == XFS_DI_VERSION_3 && xfs_be64(di + XFS_DI_INO) == ino &&
           xfs_crc_ok(fs, di, fs->inodesize, XFS_DI_CRC) && xfs_uuid_ok(fs, di + XFS_DI_UUID);
}

/* The found chunk holding group inode `agino`: the last one, or a new one
 * after it (blocks arrive in order, so inode numbers only grow). **A chunk
 * starts on the inode alignment, not on 64 inodes**: `mkfs` without sparse
 * inodes aligns to 4 blocks (32 inodes), so the root's chunk is 96..159 —
 * a new one starts at its first block's aligned boundary. */
static struct xfs_rp_found_chunk *chunk_for(const struct xfs *fs, struct xfs_rp_scan_out *o,
                                            uint32_t agino) {
    uint32_t align = (fs->inoalign > 0 ? fs->inoalign : 1u) << fs->inopblog;
    uint32_t start = align >= XFS_INODES_PER_CHUNK ? agino & ~(XFS_INODES_PER_CHUNK - 1u)
                                                   : agino / align * align;
    const struct xfs_rp_found_chunk *last = o->nchunks > 0 ? &o->chunk[o->nchunks - 1u] : NULL;
    if (last != NULL && agino - last->startino < XFS_INODES_PER_CHUNK && agino >= last->startino) {
        return &o->chunk[o->nchunks - 1u];
    }
    if (o->nchunks >= o->chunk_cap) {
        o->overflow = true;
        return NULL;
    }
    o->chunk[o->nchunks] = (struct xfs_rp_found_chunk){.startino = start};
    return &o->chunk[o->nchunks++];
}

/* One block: an inode block when any inode in it is itself; then all of its
 * inodes exist, and each is marked valid, and in use when it has a mode. */
static void look_for_inodes(const struct xfs *fs, uint32_t agno, uint32_t agbno,
                            const uint8_t *data, struct xfs_rp_scan_out *o) {
    uint64_t first = ((uint64_t)agno << (fs->agblklog + fs->inopblog)) |
                     ((uint64_t)agbno << fs->inopblog);
    bool any = false;
    for (uint32_t i = 0; !any && i < fs->inopblock; i++) {
        any = inode_here(fs, data + i * fs->inodesize, first + i);
    }
    for (uint32_t i = 0; any && i < fs->inopblock; i++) {
        uint32_t agino = (uint32_t)((uint64_t)agbno << fs->inopblog) + i;
        struct xfs_rp_found_chunk *c = chunk_for(fs, o, agino);
        uint64_t bit = c == NULL ? 0 : (uint64_t)1 << (agino - c->startino);
        const uint8_t *di = data + i * fs->inodesize;
        if (c == NULL) {
            return;
        }
        c->present |= bit;
        if (inode_here(fs, di, first + i)) {
            c->valid |= bit;
            c->used |= xfs_be16(di + XFS_DI_MODE) != 0 ? bit : 0u;
        }
    }
}

/* Whether a block is a reverse-map block of this group: magic, owner,
 * UUID and checksum, and a count its level can hold. */
static bool rmap_block_here(const struct xfs *fs, uint32_t agno, const uint8_t *data) {
    uint32_t n = xfs_be16(data + XFS_BTREE_NUMRECS), level = xfs_be16(data + XFS_BTREE_LEVEL);
    uint32_t room = fs->blocksize - fs->btree_hdr;
    uint32_t cap = level == 0 ? room / XFS_RMAP_REC_SIZE : room / (2u * XFS_RMAP_KEY_SIZE + 4u);
    return xfs_be32(data) == XFS_RMAP_MAGIC && xfs_be32(data + XFS_BTREE_OWNER) == agno &&
           level < XFS_BTREE_MAXLEVELS && n <= cap && xfs_uuid_ok(fs, data + XFS_BTREE_UUID) &&
           xfs_crc_ok(fs, data, fs->blocksize, XFS_BTREE_CRC);
}

/* A leaf's records of inodes (structures' records are recomputed, never
 * taken from a block nobody can vouch for). */
static void take_leaf(const struct xfs *fs, const uint8_t *data, struct xfs_rp_scan_out *o) {
    uint32_t n = xfs_be16(data + XFS_BTREE_NUMRECS);
    for (uint32_t i = 0; i < n; i++) {
        struct xfs_rmap_rec r;
        xfs_rmap_rec_unpack(data + fs->btree_hdr + i * XFS_RMAP_REC_SIZE, &r);
        if (r.owner >= XFS_RMAP_OWN_MIN || r.count == 0 || r.start >= o->len ||
            r.count > o->len - r.start) {
            continue; /* a structure's, or not inside the group */
        }
        if (o->nleaf >= o->leaf_cap) {
            o->overflow = true;
            return;
        }
        o->leaf[o->nleaf++] = r;
    }
}

/* A node: a candidate for the root the AGF no longer names. */
static void take_node(uint32_t agbno, const uint8_t *data, struct xfs_rp_scan_out *o) {
    if (o->nroots < RP_ROOTS_MAX) {
        o->root[o->nroots] = agbno;
        o->root_level[o->nroots++] = (uint8_t)xfs_be16(data + XFS_BTREE_LEVEL);
    }
}

static void look_at_block(const struct xfs *fs, uint32_t agno, uint32_t agbno,
                          const uint8_t *data, struct xfs_rp_scan_out *o) {
    if (o->want_chunks) {
        look_for_inodes(fs, agno, agbno, data, o);
    }
    if (o->want_rmap && rmap_block_here(fs, agno, data)) {
        o->rmap_blocks++;
        if (xfs_be16(data + XFS_BTREE_LEVEL) == 0) {
            take_leaf(fs, data, o);
        } else {
            take_node(agbno, data, o);
        }
    }
}

/* The first page boundary in `at` (NULL stays NULL): a device read straight
 * into memory goes to DMA, whose descriptors are kindest to whole pages. */
static uint8_t *page_aligned(uint8_t *at) {
    return at == NULL ? NULL : (uint8_t *)(((uintptr_t)at + 4095u) & ~(uintptr_t)4095u);
}

int xfs_rp_scan_group(struct xfs_rp *rp, uint32_t agno, uint32_t len, struct xfs_rp_scan_out *o) {
    struct xfs *fs = rp->fs;
    const struct blockdev *dev = fs->cache->dev;
    uint32_t run = RP_SCAN_BYTES / fs->blocksize;
    uint64_t base = (uint64_t)agno * fs->agblocks;
    o->len = len;
    if (dev->block_size != fs->blocksize || run == 0) {
        return xfs_rp_refuse(rp, KERR_NOTSUP, "a group scan needs device blocks of the fs's size");
    }
    if (rp->scanbuf == NULL && (rp->scanbuf = page_aligned(xfs_rp_carve(rp, RP_SCAN_BYTES + 4096u))) == NULL) {
        rp->r->arena_needed = rp->o->arena_bytes + RP_SCAN_BYTES + 4096u;
        return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold the scan's buffer");
    }
    for (uint32_t at = 0; at < len && !o->overflow; at += run) {
        uint32_t n = len - at < run ? len - at : run;
        int rc = dev->read(dev->self, base + at, n, rp->scanbuf);
        for (uint32_t i = 0; rc == KERR_OK && i < n; i++) {
            look_at_block(fs, agno, at + i, rp->scanbuf + (uint64_t)i * fs->blocksize, o);
        }
        if (rc != KERR_OK) {
            return xfs_rp_refuse(rp, rc, "a damaged group could not be read to scan it");
        }
    }
    return KERR_OK;
}
