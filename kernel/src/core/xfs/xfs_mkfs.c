/* xfs_mkfs — an empty XFS volume laid on a device (xfs.h says what kind).
 *
 * Nothing is read and no cache is used. Each allocation group gets its
 * four header sectors, four one-block trees (free space by place and by
 * size, inodes, free inodes) and four blocks on its free list; the first
 * group gets the one inode chunk that holds the root directory and the two
 * realtime files every XFS has; the middle group gets the log. */
#include "core/xfs/xfs.h"

#include <stddef.h>

#include "core/blockfill.h"
#include "core/errno.h"
#include "core/xfs/xfs_format.h"
#include "core/xfs/xfs_internal.h"
#include "lib/crc32c.h"

#define BLOCK 4096u
#define BLOCK_LOG 12u
#define INODE 512u
#define INODE_LOG 9u
#define INODES_PER_BLOCK (BLOCK / INODE)
#define CHUNK_BLOCKS (XFS_INODES_PER_CHUNK / INODES_PER_BLOCK)
#define INODE_ALIGN 4u /* blocks: a cluster of 512-byte inodes is 16 KiB */
#define GROUPS 4u
#define GROUP_BLOCKS_MAX ((1u << 28) - 8u) /* under the terabyte a group may span */
#define FREE_LIST 4u /* blocks: what two one-level trees may need to grow */
#define LOG_BLOCKS_MIN 16384u /* 64 MiB, the least `mkfs.xfs` gives */
#define LOG_BLOCKS_MAX 65536u
#define LOG_RATIO 2048u /* a block of log to this many of data */

#define SB_VERSION 0xb4a5u /* v5, v2 directories and log, aligned inodes, 32-bit links */
#define SB_V2_CRC 0x00000100u /* set on every v5 filesystem */
#define SB_FEATURES2 (XFS_SB_V2_LAZYSBCOUNT | XFS_SB_V2_ATTR2 | XFS_SB_V2_PROJID32 | SB_V2_CRC)
#define SB_IMAX_PCT 127u
#define SB_UNIT 184u
#define SB_LOGSUNIT 196u
#define SB_SPINO_ALIGN 228u
#define AGI_DIRINO 36u
#define AGI_IBLOCKS 336u
#define AGI_FBLOCKS 340u
#define DI_PROJID 20u
#define DI_CHANGECOUNT 104u
#define DIFLAG_NEWRTBM 0x0008u /* the realtime bitmap's inode says so */
#define MODE_DIR_755 040755u
#define MODE_FILE 0100000u

/* Where everything lies, in filesystem blocks. */
struct geometry {
    uint32_t sector;       /* the device's, which the headers are sized by */
    uint32_t groups, group_blocks, group_log;
    uint32_t trees;        /* a group's first tree block: after its header sectors */
    uint32_t first_free;   /* past the trees and the free list */
    uint32_t chunk;        /* the first group's inode chunk */
    uint32_t log_group, log_blocks;
    uint64_t blocks;
    uint8_t uuid[16];
};

static uint8_t block[BLOCK];
static uint8_t chunk[XFS_INODES_PER_CHUNK * INODE];

static void fill(uint8_t *p, uint8_t v, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        p[i] = v;
    }
}

static void copy(uint8_t *to, const uint8_t *from, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        to[i] = from[i];
    }
}

static void seal(uint8_t *at, uint32_t len, uint32_t crc_off) {
    fill(at + crc_off, 0, 4);
    uint32_t crc = crc32c(at, len);
    at[crc_off] = (uint8_t)crc;
    at[crc_off + 1u] = (uint8_t)(crc >> 8);
    at[crc_off + 2u] = (uint8_t)(crc >> 16);
    at[crc_off + 3u] = (uint8_t)(crc >> 24);
}

static uint32_t log2_ceil(uint32_t v) {
    uint32_t log = 0;
    while (((uint64_t)1 << log) < v) {
        log++;
    }
    return log;
}

static uint32_t round_up(uint32_t v, uint32_t to) {
    return (v + to - 1u) / to * to;
}

static int measure(const struct blockdev *dev, const struct xfs_mkfs_options *opt,
                   struct geometry *g) {
    uint64_t bytes = dev->blocks * dev->block_size, log;
    if (dev->block_size != XLOG_SECTOR || bytes < XFS_MKFS_MIN_BYTES) {
        return KERR_INVAL; /* the log made here is in 512-byte sectors */
    }
    g->sector = dev->block_size;
    g->blocks = bytes / BLOCK;
    g->groups = GROUPS;
    while ((g->blocks + g->groups - 1u) / g->groups > GROUP_BLOCKS_MAX) {
        g->groups *= 2u;
    }
    g->group_blocks = (uint32_t)((g->blocks + g->groups - 1u) / g->groups);
    g->group_log = log2_ceil(g->group_blocks);
    g->trees = (4u * g->sector + BLOCK - 1u) / BLOCK;
    g->first_free = g->trees + 4u + FREE_LIST;
    g->chunk = round_up(g->first_free, INODE_ALIGN);
    log = g->blocks / LOG_RATIO;
    g->log_blocks = log < LOG_BLOCKS_MIN ? LOG_BLOCKS_MIN
                                         : (log > LOG_BLOCKS_MAX ? LOG_BLOCKS_MAX : (uint32_t)log);
    g->log_group = g->groups / 2u;
    copy(g->uuid, opt->random, 16);
    g->uuid[6] = (uint8_t)((g->uuid[6] & 0x0fu) | 0x40u); /* a version 4 identity */
    g->uuid[8] = (uint8_t)((g->uuid[8] & 0x3fu) | 0x80u);
    return KERR_OK;
}

/* How long group `agno` is: the last one takes what is left. */
static uint32_t group_length(const struct geometry *g, uint32_t agno) {
    return agno + 1u < g->groups ? g->group_blocks
                                 : (uint32_t)(g->blocks - (uint64_t)agno * g->group_blocks);
}

/* A group's free space: one run after its metadata, and in the first group
 * the few blocks before the aligned inode chunk as a run of their own. */
struct free_runs {
    uint32_t count;
    uint32_t start[2], length[2];
};

static struct free_runs free_runs_of(const struct geometry *g, uint32_t agno) {
    struct free_runs r = {0};
    uint32_t from = g->first_free;
    if (agno == 0) {
        if (g->chunk > g->first_free) {
            r.start[r.count] = g->first_free;
            r.length[r.count++] = g->chunk - g->first_free;
        }
        from = g->chunk + CHUNK_BLOCKS;
    }
    if (agno == g->log_group) {
        from += g->log_blocks;
    }
    r.start[r.count] = from;
    r.length[r.count++] = group_length(g, agno) - from;
    return r;
}

static uint32_t free_blocks_of(const struct free_runs *r) {
    return r->length[0] + (r->count > 1u ? r->length[1] : 0);
}

static uint64_t byte_of(const struct geometry *g, uint32_t agno, uint32_t agbno) {
    return ((uint64_t)agno * g->group_blocks + agbno) * BLOCK;
}

static uint64_t root_ino(const struct geometry *g) {
    return (uint64_t)g->chunk * INODES_PER_BLOCK;
}

/* The filesystem block number of a place in a group, as the superblock
 * names the log's start: the group in the bits above the group's size. */
static uint64_t fsblock_of(const struct geometry *g, uint32_t agno, uint32_t agbno) {
    return ((uint64_t)agno << g->group_log) | agbno;
}

static uint64_t free_blocks_in_all(const struct geometry *g) {
    uint64_t total = 0;
    for (uint32_t a = 0; a < g->groups; a++) {
        struct free_runs r = free_runs_of(g, a);
        total += free_blocks_of(&r) + FREE_LIST;
    }
    return total;
}

static void sb_geometry(uint8_t *sb, const struct geometry *g) {
    xfs_put_be32(sb, XFS_SB_MAGIC);
    xfs_put_be32(sb + XFS_SB_BLOCKSIZE, BLOCK);
    xfs_put_be64(sb + XFS_SB_DBLOCKS, g->blocks);
    copy(sb + XFS_SB_UUID, g->uuid, 16);
    xfs_put_be64(sb + XFS_SB_LOGSTART, fsblock_of(g, g->log_group, g->first_free));
    xfs_put_be64(sb + XFS_SB_ROOTINO, root_ino(g));
    xfs_put_be64(sb + XFS_SB_RBMINO, root_ino(g) + 1u);
    xfs_put_be64(sb + XFS_SB_RSUMINO, root_ino(g) + 2u);
    xfs_put_be32(sb + XFS_SB_REXTSIZE, 1u);
    xfs_put_be32(sb + XFS_SB_AGBLOCKS, g->group_blocks);
    xfs_put_be32(sb + XFS_SB_AGCOUNT, g->groups);
    xfs_put_be32(sb + XFS_SB_LOGBLOCKS, g->log_blocks);
    xfs_put_be16(sb + XFS_SB_VERSIONNUM, SB_VERSION);
    xfs_put_be16(sb + XFS_SB_SECTSIZE, (uint16_t)g->sector);
    xfs_put_be16(sb + XFS_SB_INODESIZE, INODE);
    xfs_put_be16(sb + XFS_SB_INOPBLOCK, INODES_PER_BLOCK);
    sb[XFS_SB_BLOCKLOG] = BLOCK_LOG;
    sb[XFS_SB_SECTLOG] = (uint8_t)log2_ceil(g->sector);
    sb[XFS_SB_INODELOG] = INODE_LOG;
    sb[XFS_SB_INOPBLOG] = BLOCK_LOG - INODE_LOG;
    sb[XFS_SB_AGBLKLOG] = (uint8_t)g->group_log;
}

static void sb_counts_and_features(uint8_t *sb, const struct geometry *g) {
    sb[SB_IMAX_PCT] = 25u;
    xfs_put_be64(sb + XFS_SB_ICOUNT, XFS_INODES_PER_CHUNK);
    xfs_put_be64(sb + XFS_SB_IFREE, XFS_INODES_PER_CHUNK - 3u);
    xfs_put_be64(sb + XFS_SB_FDBLOCKS, free_blocks_in_all(g));
    xfs_put_be64(sb + XFS_SB_UQUOTINO, UINT64_MAX); /* no quota files */
    xfs_put_be64(sb + XFS_SB_GQUOTINO, UINT64_MAX);
    xfs_put_be64(sb + XFS_SB_PQUOTINO, UINT64_MAX);
    xfs_put_be32(sb + XFS_SB_INOALIGNMT, INODE_ALIGN);
    xfs_put_be32(sb + SB_LOGSUNIT, 1u);
    xfs_put_be32(sb + XFS_SB_FEATURES2, SB_FEATURES2);
    xfs_put_be32(sb + XFS_SB_BAD_FEATURES2, SB_FEATURES2);
    xfs_put_be32(sb + XFS_SB_FEAT_RO_COMPAT, XFS_FEAT_RO_FINOBT | XFS_FEAT_RO_INOBTCNT);
    xfs_put_be32(sb + XFS_SB_FEAT_INCOMPAT, XFS_FEAT_IN_FTYPE | XFS_FEAT_IN_BIGTIME);
}

static void superblock(uint8_t *sb, const struct geometry *g, const char *label) {
    sb_geometry(sb, g);
    sb_counts_and_features(sb, g);
    for (uint32_t i = 0; label != NULL && label[i] != '\0' && i < XFS_SB_LABEL_MAX; i++) {
        sb[XFS_SB_FNAME + i] = (uint8_t)label[i];
    }
    seal(sb, g->sector, XFS_SB_CRC);
}

static void agf(uint8_t *at, const struct geometry *g, uint32_t agno) {
    struct free_runs r = free_runs_of(g, agno);
    xfs_put_be32(at, XFS_AGF_MAGIC);
    xfs_put_be32(at + 4u, 1u);
    xfs_put_be32(at + XFS_AGF_SEQNO, agno);
    xfs_put_be32(at + XFS_AGF_LENGTH, group_length(g, agno));
    xfs_put_be32(at + XFS_AGF_ROOTS, g->trees);
    xfs_put_be32(at + XFS_AGF_ROOTS + 4u, g->trees + 1u);
    xfs_put_be32(at + XFS_AGF_LEVELS, 1u);
    xfs_put_be32(at + XFS_AGF_LEVELS + 4u, 1u);
    xfs_put_be32(at + XFS_AGF_FLLAST, FREE_LIST - 1u);
    xfs_put_be32(at + XFS_AGF_FLCOUNT, FREE_LIST);
    xfs_put_be32(at + XFS_AGF_FREEBLKS, free_blocks_of(&r));
    xfs_put_be32(at + XFS_AGF_LONGEST, r.length[r.count - 1u]);
    copy(at + XFS_AGF_UUID, g->uuid, 16);
    seal(at, g->sector, XFS_AGF_CRC);
}

static void agi(uint8_t *at, const struct geometry *g, uint32_t agno) {
    bool first = agno == 0;
    xfs_put_be32(at, XFS_AGI_MAGIC);
    xfs_put_be32(at + 4u, 1u);
    xfs_put_be32(at + XFS_AGI_SEQNO, agno);
    xfs_put_be32(at + XFS_AGI_LENGTH, group_length(g, agno));
    xfs_put_be32(at + XFS_AGI_COUNT, first ? XFS_INODES_PER_CHUNK : 0);
    xfs_put_be32(at + XFS_AGI_ROOT, g->trees + 2u);
    xfs_put_be32(at + XFS_AGI_LEVEL, 1u);
    xfs_put_be32(at + XFS_AGI_FREECOUNT, first ? XFS_INODES_PER_CHUNK - 3u : 0);
    xfs_put_be32(at + XFS_AGI_NEWINO, first ? (uint32_t)root_ino(g) : XFS_NULL_AGINO);
    xfs_put_be32(at + AGI_DIRINO, XFS_NULL_AGINO);
    fill(at + XFS_AGI_UNLINKED, 0xffu, XFS_AGI_UNLINKED_BUCKETS * 4u);
    copy(at + XFS_AGI_UUID, g->uuid, 16);
    xfs_put_be32(at + XFS_AGI_FREE_ROOT, g->trees + 3u);
    xfs_put_be32(at + XFS_AGI_FREE_LEVEL, 1u);
    xfs_put_be32(at + AGI_IBLOCKS, 1u);
    xfs_put_be32(at + AGI_FBLOCKS, 1u);
    seal(at, g->sector, XFS_AGI_CRC);
}

/* The free list: its four blocks named, every other place empty. */
static void agfl(uint8_t *at, const struct geometry *g, uint32_t agno) {
    fill(at + XFS_AGFL_BNO, 0xffu, g->sector - XFS_AGFL_BNO);
    xfs_put_be32(at, XFS_AGFL_MAGIC);
    xfs_put_be32(at + XFS_AGFL_SEQNO, agno);
    copy(at + XFS_AGFL_UUID, g->uuid, 16);
    for (uint32_t i = 0; i < FREE_LIST; i++) {
        xfs_put_be32(at + XFS_AGFL_BNO + i * 4u, g->trees + 4u + i);
    }
    seal(at, g->sector, XFS_AGFL_CRC);
}

/* A group's four header sectors, in as many blocks as they take. */
static int write_headers(const struct blockdev *dev, const struct geometry *g, uint32_t agno,
                         const char *label) {
    static uint8_t headers[4u * BLOCK];
    fill(headers, 0, sizeof headers);
    superblock(headers, g, label);
    agf(headers + XFS_AGF_SECTOR * g->sector, g, agno);
    agi(headers + XFS_AGI_SECTOR * g->sector, g, agno);
    agfl(headers + XFS_AGFL_SECTOR * g->sector, g, agno);
    return blockfill_put(dev, byte_of(g, agno, 0), headers, g->trees * BLOCK);
}

/* An empty one-block tree in `block`: the header every short-form tree
 * block of a v5 filesystem starts with, its records to follow. */
static void tree_block(const struct geometry *g, uint32_t magic, uint32_t agno, uint32_t agbno,
                       uint32_t records) {
    fill(block, 0, BLOCK);
    xfs_put_be32(block, magic);
    xfs_put_be16(block + XFS_BTREE_NUMRECS, (uint16_t)records);
    xfs_put_be32(block + XFS_BTREE_LEFTSIB, XFS_NULL_AGBNO);
    xfs_put_be32(block + XFS_BTREE_RIGHTSIB, XFS_NULL_AGBNO);
    xfs_put_be64(block + XFS_BTREE_BLKNO, byte_of(g, agno, agbno) / 512u);
    copy(block + XFS_BTREE_UUID, g->uuid, 16);
    xfs_put_be32(block + XFS_BTREE_OWNER, agno);
}

static int put_tree(const struct blockdev *dev, const struct geometry *g, uint32_t agno,
                    uint32_t agbno) {
    seal(block, BLOCK, XFS_BTREE_CRC);
    return blockfill_put(dev, byte_of(g, agno, agbno), block, BLOCK);
}

/* The two free-space trees. By place the runs are in order already; by
 * size the short run before the inode chunk comes first, as it does. */
static int write_space_trees(const struct blockdev *dev, const struct geometry *g, uint32_t agno) {
    struct free_runs r = free_runs_of(g, agno);
    int rc = KERR_OK;
    for (uint32_t t = 0; rc == KERR_OK && t < 2u; t++) {
        tree_block(g, t == 0 ? XFS_BNOBT_MAGIC : XFS_CNTBT_MAGIC, agno, g->trees + t, r.count);
        for (uint32_t i = 0; i < r.count; i++) {
            uint8_t *rec = block + XFS_BTREE_RECORDS + i * XFS_ALLOC_REC_SIZE;
            xfs_put_be32(rec + XFS_ALLOC_REC_STARTBLOCK, r.start[i]);
            xfs_put_be32(rec + XFS_ALLOC_REC_BLOCKCOUNT, r.length[i]);
        }
        rc = put_tree(dev, g, agno, g->trees + t);
    }
    return rc;
}

/* The inode tree and the free-inode tree: in the first group both name the
 * one chunk, whose first three inodes are in use; elsewhere both are empty. */
static int write_inode_trees(const struct blockdev *dev, const struct geometry *g, uint32_t agno) {
    int rc = KERR_OK;
    for (uint32_t t = 0; rc == KERR_OK && t < 2u; t++) {
        tree_block(g, t == 0 ? XFS_INOBT_MAGIC : XFS_FINOBT_MAGIC, agno, g->trees + 2u + t,
                   agno == 0 ? 1u : 0);
        if (agno == 0) {
            uint8_t *rec = block + XFS_BTREE_RECORDS;
            xfs_put_be32(rec + XFS_INOBT_REC_STARTINO, (uint32_t)root_ino(g));
            xfs_put_be32(rec + XFS_INOBT_REC_FREECOUNT, XFS_INODES_PER_CHUNK - 3u);
            xfs_put_be64(rec + XFS_INOBT_REC_FREE, ~(uint64_t)7u);
        }
        rc = put_tree(dev, g, agno, g->trees + 2u + t);
    }
    return rc;
}

/* What every inode of a new chunk carries, used or not. */
static void blank_inode(uint8_t *di, const struct geometry *g, uint64_t ino, uint32_t gen) {
    xfs_put_be16(di + XFS_DI_MAGIC, XFS_DINODE_MAGIC);
    di[XFS_DI_VERSION] = XFS_DI_VERSION_3;
    xfs_put_be32(di + XFS_DI_GEN, gen);
    xfs_put_be32(di + XFS_DI_NEXT_UNLINKED, XFS_NULL_AGINO);
    xfs_put_be64(di + XFS_DI_INO, ino);
    copy(di + XFS_DI_UUID, g->uuid, 16);
}

/* One of the three inodes in use: its mode, how its data is kept, its
 * link count, and the time it was made in the form past 2038. */
static void used_inode(uint8_t *di, uint16_t mode, uint8_t format, uint32_t links, uint64_t now_s) {
    uint64_t stamp = (now_s + XFS_BIGTIME_EPOCH_OFFSET) * 1000000000ull;
    xfs_put_be16(di + XFS_DI_MODE, mode);
    di[XFS_DI_FORMAT] = format;
    xfs_put_be32(di + XFS_DI_NLINK, links);
    xfs_put_be64(di + XFS_DI_ATIME, stamp);
    xfs_put_be64(di + XFS_DI_MTIME, stamp);
    xfs_put_be64(di + XFS_DI_CTIME, stamp);
    xfs_put_be64(di + XFS_DI_CRTIME, stamp);
    di[XFS_DI_AFORMAT] = XFS_DINODE_FMT_EXTENTS;
    xfs_put_be64(di + DI_CHANGECOUNT, 1u);
    xfs_put_be64(di + XFS_DI_FLAGS2, XFS_DIFLAG2_BIGTIME);
}

/* The root directory (empty, kept inside its inode, its own parent), the
 * realtime bitmap and the realtime summary: the first three of the chunk. */
static void first_inodes(const struct geometry *g, uint64_t now_s) {
    uint8_t *root = chunk, *bitmap = chunk + INODE, *summary = chunk + 2u * INODE;
    used_inode(root, MODE_DIR_755, XFS_DINODE_FMT_LOCAL, 2u, now_s);
    xfs_put_be64(root + XFS_DI_SIZE, 6u);
    xfs_put_be32(root + XFS_DI_V3_SIZE + XFS_DIR_SF_PARENT, (uint32_t)root_ino(g));
    used_inode(bitmap, MODE_FILE, XFS_DINODE_FMT_EXTENTS, 1u, now_s);
    xfs_put_be16(bitmap + XFS_DI_FLAGS, DIFLAG_NEWRTBM);
    xfs_put_be64(bitmap + XFS_DI_ATIME, 0); /* where the bitmap keeps a sequence number */
    used_inode(summary, MODE_FILE, XFS_DINODE_FMT_EXTENTS, 1u, now_s);
}

static int write_inode_chunk(const struct blockdev *dev, const struct geometry *g,
                             const struct xfs_mkfs_options *opt) {
    uint32_t gen = xfs_be32(opt->random + 16u);
    fill(chunk, 0, sizeof chunk);
    for (uint32_t i = 0; i < XFS_INODES_PER_CHUNK; i++) {
        blank_inode(chunk + i * INODE, g, root_ino(g) + i, gen);
    }
    first_inodes(g, opt->now_s);
    for (uint32_t i = 0; i < XFS_INODES_PER_CHUNK; i++) {
        seal(chunk + i * INODE, INODE, XFS_DI_CRC);
    }
    return blockfill_put(dev, byte_of(g, 0, g->chunk), chunk, sizeof chunk);
}

/* The header of the log's one record: cycle 1, its own tail, one operation
 * in one sector of data. */
static void log_header(uint8_t *record, const struct geometry *g) {
    uint64_t lsn = (uint64_t)1 << 32;
    xfs_put_be32(record + XLOG_REC_MAGIC, XLOG_MAGIC);
    xfs_put_be32(record + XLOG_REC_CYCLE, 1u);
    xfs_put_be32(record + XLOG_REC_VERSION, 2u);
    xfs_put_be32(record + XLOG_REC_LEN, XLOG_SECTOR);
    xfs_put_be64(record + XLOG_REC_LSN, lsn);
    xfs_put_be64(record + XLOG_REC_TAIL_LSN, lsn);
    xfs_put_be32(record + XLOG_REC_PREV_BLOCK, 0xffffffffu); /* no record before it */
    xfs_put_be32(record + XLOG_REC_NUM_OPS, 1u);
    xfs_put_be32(record + XLOG_REC_FMT, XLOG_FMT_LINUX_LE);
    copy(record + XLOG_REC_FS_UUID, g->uuid, 16);
    xfs_put_be32(record + XLOG_REC_SIZE, XLOG_ICLOG_SIZE);
}

/* The unmount operation in the record's data sector, then the sector's
 * first word moved to the header and the cycle put in its place, as every
 * sector of a log has it. */
static void log_unmount(uint8_t *record) {
    uint8_t *op = record + XLOG_REC_HDR_SIZE;
    xfs_put_be32(op + XLOG_OP_TID, XLOG_UNMOUNT_TID);
    xfs_put_be32(op + XLOG_OP_LEN, 8u);
    op[XLOG_OP_CLIENTID] = XLOG_CLIENT_LOG;
    op[XLOG_OP_FLAGS] = XLOG_UNMOUNT_TRANS;
    xfs_put_be16(op + XLOG_OP_HDR_SIZE, XLOG_UNMOUNT_MAGIC);
    copy(record + XLOG_REC_CYCLE_DATA, op, 4);
    xfs_put_be32(op, 1u);
}

/* **The log, as `mkfs.xfs` leaves it**: zeroes, and at its start one record
 * of cycle 1 holding the unmount operation, which says the volume was put
 * down clean. All zeroes would also read as a clean log, but as cycle 0,
 * and `xfs_repair` then finds the metadata (stamped 0:0) not behind it. */
static int write_log(const struct blockdev *dev, const struct geometry *g) {
    static uint8_t record[XLOG_REC_HDR_SIZE + XLOG_SECTOR];
    uint64_t at = byte_of(g, g->log_group, g->first_free);
    uint32_t crc;
    int rc = blockfill_zero(dev, at, (uint64_t)g->log_blocks * BLOCK);
    fill(record, 0, sizeof record);
    log_header(record, g);
    log_unmount(record);
    crc = crc32c_update(CRC32C_SEED, record, XLOG_REC_STRUCT_PADDED);
    crc = ~crc32c_update(crc, record + XLOG_REC_HDR_SIZE, XLOG_SECTOR);
    for (uint32_t i = 0; i < 4u; i++) {
        record[XLOG_REC_CRC + i] = (uint8_t)(crc >> (8u * i));
    }
    return rc != KERR_OK ? rc : blockfill_put(dev, at, record, sizeof record);
}

static int write_group(const struct blockdev *dev, const struct geometry *g, uint32_t agno,
                       const char *label) {
    int rc = write_space_trees(dev, g, agno);
    rc = rc != KERR_OK ? rc : write_inode_trees(dev, g, agno);
    rc = rc != KERR_OK ? rc : blockfill_zero(dev, byte_of(g, agno, g->trees + 4u), FREE_LIST * BLOCK);
    /* The headers last: a group is not there until its trees are. */
    return rc != KERR_OK ? rc : write_headers(dev, g, agno, label);
}

int xfs_mkfs(const struct blockdev *dev, const struct xfs_mkfs_options *opt) {
    static struct geometry g;
    int rc;
    g = (struct geometry){0};
    rc = measure(dev, opt, &g);
    if (rc != KERR_OK) {
        return rc;
    }
    /* The old superblock goes first: a format cut short leaves no volume,
     * never the old one's header over the new one's groups. */
    rc = blockfill_zero(dev, 0, BLOCK);
    rc = rc != KERR_OK ? rc : write_log(dev, &g);
    rc = rc != KERR_OK ? rc : write_inode_chunk(dev, &g, opt);
    for (uint32_t a = g.groups; rc == KERR_OK && a > 0; a--) {
        rc = write_group(dev, &g, a - 1u, opt->label);
    }
    return rc != KERR_OK || dev->flush == NULL ? rc : dev->flush(dev->self);
}
