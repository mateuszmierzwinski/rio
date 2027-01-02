#include "core/bytes.h"
#include "core/bcache.h"
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"
#include "lib/crc32c.h"

#include <stddef.h>

/* ── writing the log ──────────────────────────────────────────────────────
 *
 * A metadata change goes to the log before it goes to its place, which is
 * the whole of what a journal is for; replaying one after a crash is
 * xfs_logreplay.c.
 *
 * **A transaction leaves the log dirty.** The unmount record that says the
 * log is clean is written only by a checkpoint (xfs_log_checkpoint, which
 * is xfs_flush): the log's blocks reach the device first, then the in-place
 * blocks they describe, and only then the unmount record. It used to
 * follow every transaction, while the transaction's in-place blocks were
 * still dirty in the cache — so after a power cut the log said "clean" over
 * half-written metadata, the mount skipped the check and the replay, and
 * the board's root came up read-write with two unreadable inodes
 * (2026-12-13). Every record since the last checkpoint names the first of
 * them as its tail, so a replay starts there.
 *
 * **The log is a ring, and it is appended to as Linux appends to it.** Each
 * record — a transaction, or a checkpoint's unmount record — goes at the head
 * the mount found (xfs_log.c), in the head's cycle, padded to the log's
 * stripe unit, and a record that runs past the end continues at the start
 * with its blocks stamped one cycle on. This was once simpler: every batch
 * was written from block 0, in cycle 1, with zeroes after it. That held on a
 * log `mkfs` had just made, and nowhere else — on a log Linux had wrapped it
 * left a cycle-1 record ahead of newer ones, and `xfs_repair` called the log
 * dirty; on a 4 KiB-sector drive it left the head where the drive cannot
 * write.
 *
 * The record format is the one the formatter already writes
 * (userland/internal/xfsmk/write_log.go) and the reader already parses: a
 * 512-byte header, then the operations, with every data sector's first word
 * replaced by the cycle number and the displaced word kept in the header.
 */



#define XFS_LOG_TID_SEED  0x6d6b7472u /* "mktr": where the ids of a mount's transactions start from */
/* A checkpoint is taken before the log holds more open transactions than
 * this: well inside what the replay tracks (COMMITTED_MAX). */
#define XFS_LOG_TXNS_MAX  4096u
/* Words of a buffer item's bitmap for the largest block logged whole: 64 KiB. */
#define XFS_LOG_BLF_WORDS_MAX 16u
/* The transaction header, which is an **operation of its own**: the start
 * operation carries no data at all, and recovery checks this magic on the
 * first operation that does. Getting that wrong — putting the header on the
 * start operation — is what `xfs_logprint` was reporting as "bad header
 * magic number", and reading our own bytes back out of the image is what
 * settled where it belongs. Its three words are native-endian, like the
 * unmount record's magic, because recovery reads them as plain `uint`s. */
#define XFS_TRANS_SETATTR_SIZE 2u          /* what a size change is */


/* The inode item's format header, as the log carries it (56 bytes in v5). */

/* The logged form of an inode core: 176 bytes at the **same offsets** as the
 * on-disk core, but **native-endian**. Confirmed field by field against
 * `xfs_logprint`, which reads back the mode, version, format, size, block
 * count and extent count it was given (XFS.md §9). */
#define XFS_LOG_DINODE_SIZE 176u

static void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v) {
    put_be16(p, (uint16_t)(v >> 16));
    put_be16(p + 2, (uint16_t)v);
}

static void put_be64(uint8_t *p, uint64_t v) {
    put_be32(p, (uint32_t)(v >> 32));
    put_be32(p + 4, (uint32_t)v);
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_le64(uint8_t *p, uint64_t v) {
    for (uint32_t i = 0; i < 8; i++) {
        p[i] = (uint8_t)(v >> (8u * i));
    }
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void copy(uint8_t *dst, const uint8_t *src, uint32_t n) {
    (void)memmove(dst, src, n);
}

static void zero(uint8_t *dst, uint32_t n) {
    (void)memset(dst, 0, n);
}

/* Every multi-byte field of an inode core whose place does not depend on
 * the inode's flags, so that each can be turned round on its own. The two
 * gaps — the pad at 24 and the on-disk `di_next_unlinked`/`di_crc` at 96 —
 * have no counterpart in the logged form and are left alone. */
static const struct field {
    uint8_t off;
    uint8_t len;
} CORE_FIELDS[] = {
    {0, 2},   {2, 2},   {4, 1},   {5, 1},  {6, 2},   {8, 4},   {12, 4},  {16, 4},
    {20, 2},  {22, 2},  {56, 8},  {64, 8}, {72, 4},  {76, 4},  {80, 2},  {82, 1},
    {83, 1},  {84, 4},  {88, 2},  {90, 2}, {92, 4},  {104, 8}, {112, 8}, {120, 8},
    {128, 4}, {152, 8},
};

/* **The fields whose shape the inode's flags decide.** A timestamp is two
 * 32-bit words (seconds, nanoseconds) — reversed as one quantity they would
 * swap — unless the inode has big timestamps, when it is one 64-bit count
 * and reversing its halves separately swaps *them*. Offset 24 is a pad and
 * a 16-bit flush counter, unless the inode uses 64-bit extent counts, when
 * it is the data fork's count: `mkfs.xfs` makes both the default, and a log
 * Linux wrote came back with every file's extent count lost. */
static const struct field SMALL_TIMES[] = {{32, 4},  {36, 4},  {40, 4}, {44, 4},
                                           {48, 4},  {52, 4},  {144, 4}, {148, 4}};
static const struct field BIG_TIMES[] = {{32, 8}, {40, 8}, {48, 8}, {144, 8}};
static const struct field SMALL_COUNTS[] = {{30, 2}};
static const struct field BIG_COUNTS[] = {{24, 8}};

/* Reverses each field of `table` that lies within `core`. */
static void swap_fields(uint8_t *to, const uint8_t *from, uint32_t core,
                        const struct field *table, uint32_t n) {
    for (uint32_t f = 0; f < n; f++) {
        uint32_t off = table[f].off, len = table[f].len;
        if (off + len > core) {
            continue; /* a field this inode's core does not have */
        }
        for (uint32_t i = 0; i < len; i++) {
            to[off + i] = from[off + len - 1u - i];
        }
    }
}

/* **The table runs past a v4 inode's core**, so `core` bounds it: on a v2
 * inode the core ends at 100 and every v3 offset is inside the file's own
 * fork, which writing a field there would overwrite. `flags2` is the
 * inode's (0 on v4, which has neither feature). */
static void copy_core_fields(uint8_t *to, const uint8_t *from, uint32_t core, uint64_t flags2) {
    bool big_times = (flags2 & XFS_DIFLAG2_BIGTIME) != 0;
    bool big_counts = (flags2 & XFS_DIFLAG2_NREXT64) != 0;
    swap_fields(to, from, core, CORE_FIELDS, sizeof CORE_FIELDS / sizeof CORE_FIELDS[0]);
    swap_fields(to, from, core, big_times ? BIG_TIMES : SMALL_TIMES,
                big_times ? 4u : sizeof SMALL_TIMES / sizeof SMALL_TIMES[0]);
    swap_fields(to, from, core, big_counts ? BIG_COUNTS : SMALL_COUNTS, 1u);
    if (XFS_DI_UUID + 16u <= core) {
        copy(to + XFS_DI_UUID, from + XFS_DI_UUID, 16);
    }
}

/* The flags that decide the core's shape: big-endian on disk. */
static uint64_t disk_flags2(const uint8_t *di, uint32_t core) {
    return XFS_DI_FLAGS2 + 8u <= core ? xfs_be64(di + XFS_DI_FLAGS2) : 0;
}

/* And in the log, in the host's order (little-endian on everything this
 * kernel runs on). */
static uint64_t logged_flags2(const uint8_t *logged, uint32_t core) {
    uint64_t v = 0;
    if (XFS_DI_FLAGS2 + 8u > core) {
        return 0;
    }
    for (uint32_t i = 0; i < 8u; i++) {
        v |= (uint64_t)logged[XFS_DI_FLAGS2 + i] << (8u * i);
    }
    return v;
}

/* Turns an on-disk inode core into the form the log carries: the same
 * fields in the same places, each one reversed, and the UUID copied. */
static void log_dinode_from_disk(uint8_t *out, const uint8_t *di, uint32_t core) {
    zero(out, XFS_LOG_DINODE_SIZE);
    copy_core_fields(out, di, core, disk_flags2(di, core));
}

/* The inverse, for replay: a logged inode core back into an on-disk one.
 *
 * **A logged inode is not an on-disk inode.** Each field keeps its offset
 * but is written in the host's byte order rather than big-endian. Copying
 * the logged bytes straight into the inode wrote a little-endian core over
 * a big-endian one — which is what the first version of replay did.
 *
 * Field by field, and **only** the fields in the tables: a wholesale copy
 * would also zero `di_next_unlinked`, which the log does not carry and the
 * unlinked list needs. The caller reseals. */
void xfs_log_dinode_to_disk(uint8_t *di, const uint8_t *logged, uint32_t core) {
    copy_core_fields(di, logged, core, logged_flags2(logged, core));
}

/* A record under construction: the header block, then as many data blocks
 * as one header can describe — larger than a kernel stack may carry, so the
 * volume's scratch, one transaction's at a time under the volume lock. */
static uint8_t *record_of(const struct xfs *fs) {
    return xfs_scratch_of(fs)->log_record;
}

/* Bytes of operations in the record, past the header. */
static uint32_t *used_of(const struct xfs *fs) {
    return &xfs_scratch_of(fs)->log_record_used;
}

/* One operation header plus its payload. */
/* **A transaction's operations are `TRANS`'s, the unmount record `LOG`'s.**
 * Every operation said `LOG` here, and Linux recovery skips `LOG`
 * operations: a log this kernel left dirty would have been ignored by
 * Linux, and its changes lost. */
static int put_op(const struct xfs *fs, uint32_t tid, uint8_t flags, const uint8_t *data,
                  uint32_t len) {
    uint8_t *op = record_of(fs) + XLOG_REC_HDR_SIZE + (*used_of(fs));
    if (XLOG_REC_HDR_SIZE + (*used_of(fs)) + XLOG_OP_HDR_SIZE + len > XFS_RECORD_MAX_BYTES) {
        return KERR_2BIG;
    }
    put_be32(op + XLOG_OP_TID, tid);
    put_be32(op + XLOG_OP_LEN, len);
    op[XLOG_OP_CLIENTID] = (flags & XLOG_UNMOUNT_TRANS) != 0 ? XLOG_CLIENT_LOG : XLOG_CLIENT_TRANS;
    op[XLOG_OP_FLAGS] = flags;
    if (len > 0) {
        copy(op + XLOG_OP_HDR_SIZE, data, len);
    }
    (*used_of(fs)) += XLOG_OP_HDR_SIZE + len;
    return KERR_OK;
}

static uint64_t log_blocks(const struct xfs *fs) {
    return (uint64_t)fs->logblocks * (fs->blocksize / XLOG_SECTOR);
}

/* The data blocks a record of the built operations takes: enough for them,
 * and then enough more that header and data together are a whole number of
 * the log's roundoff — the padding Linux adds, and counts in `h_len`, so
 * that every record starts where a 4 KiB-sector drive can write. */
static uint32_t data_blocks(const struct xfs *fs) {
    uint32_t need = ((*used_of(fs)) + XLOG_SECTOR - 1u) / XLOG_SECTOR;
    uint32_t unit = fs->log_roundoff == 0 ? 1u : fs->log_roundoff;
    return ((1u + need + unit - 1u) / unit) * unit - 1u;
}

/* Replaces each data block's first word with its cycle, keeping the word it
 * displaced in the header. The cycle is the record's, **plus one** for a
 * block that wraps past the end of the log to its start: that is the cycle
 * those blocks belong to, and what Linux stamps there (`xlog_sync`). */
static void pack_cycles(const struct xfs *fs, uint32_t sectors) {
    uint64_t blocks = log_blocks(fs);
    for (uint32_t i = 0; i < sectors; i++) {
        uint8_t *sector = record_of(fs) + XLOG_REC_HDR_SIZE + i * XLOG_SECTOR;
        bool wrapped = fs->log_head + 1u + i >= blocks;
        copy(record_of(fs) + XLOG_REC_CYCLE_DATA + i * 4u, sector, 4);
        put_be32(sector, fs->log_cycle + (wrapped ? 1u : 0u));
    }
}

/* The LSN the next record at the head will carry: its cycle and block. */
static uint64_t head_lsn(const struct xfs *fs) {
    return ((uint64_t)fs->log_cycle << 32) | fs->log_head;
}

/* The record header, at the head in the head's cycle. Its tail is `tail`:
 * the oldest record whose in-place blocks may not have reached the device
 * — the first since the last checkpoint — or the record itself when there
 * is none, which is what a checkpoint's unmount record names. */
static void put_header(const struct xfs *fs, uint32_t sectors, uint32_t nops, uint64_t tail) {
    uint64_t lsn = head_lsn(fs);
    uint8_t *rec = record_of(fs);
    put_be32(rec + XLOG_REC_MAGIC, XLOG_MAGIC);
    put_be32(rec + XLOG_REC_CYCLE, fs->log_cycle);
    put_be32(rec + XLOG_REC_VERSION, 2);
    put_be32(rec + XLOG_REC_LEN, sectors * XLOG_SECTOR);
    put_be64(rec + XLOG_REC_LSN, lsn);
    put_be64(rec + XLOG_REC_TAIL_LSN, tail);
    put_be32(rec + XLOG_REC_PREV_BLOCK, (uint32_t)fs->log_last);
    put_be32(rec + XLOG_REC_NUM_OPS, nops);
    put_be32(rec + XLOG_REC_FMT, XLOG_FMT_LINUX_LE);
    copy(rec + XLOG_REC_FS_UUID, fs->uuid, 16);
    put_be32(rec + XLOG_REC_SIZE, XLOG_ICLOG_SIZE);
}

/* The record's checksum: over the header as a structure — with the checksum
 * field itself counted as zero — and then over the packed data. */
static void seal(const struct xfs *fs, uint32_t sectors) {
    uint32_t crc = CRC32C_SEED;
    put_le32(record_of(fs) + XLOG_REC_CRC, 0);
    crc = crc32c_update(crc, record_of(fs), XLOG_REC_STRUCT_PADDED); /* as a 64-bit Linux sums it */
    crc = crc32c_update(crc, record_of(fs) + XLOG_REC_HDR_SIZE, sectors * XLOG_SECTOR);
    put_le32(record_of(fs) + XLOG_REC_CRC, ~crc);
}

/* Writes the built record at the head — in two pieces when it runs past
 * the end of the log — and moves the head past it.
 *
 * **The log is addressed in 512-byte basic blocks**, not in filesystem
 * blocks, and a record's `h_lsn` names one of those. Writing at a
 * filesystem block while the header claimed a basic block put the unmount
 * record eight blocks from where it said it was, and `xfs_repair` declared
 * the log to hold changes that had to be replayed. */
static int flush_record(struct xfs *fs, uint32_t sectors) {
    uint64_t blocks = log_blocks(fs), total = 1u + sectors;
    uint64_t first = blocks - fs->log_head < total ? blocks - fs->log_head : total;
    int rc = bcache_pwrite(fs->log_cache, fs->log_base + fs->log_head * XLOG_SECTOR,
                           record_of(fs),
                           (uint32_t)(first * XLOG_SECTOR));
    if (rc == KERR_OK && first < total) {
        rc = bcache_pwrite(fs->log_cache, fs->log_base, record_of(fs) + first * XLOG_SECTOR,
                           (uint32_t)((total - first) * XLOG_SECTOR));
    }
    if (rc != KERR_OK) {
        return rc;
    }
    fs->log_last = fs->log_head;
    fs->log_head += total;
    if (fs->log_head >= blocks) {
        fs->log_head -= blocks;
        fs->log_cycle++;
    }
    return KERR_OK;
}

/* Turns the operations built so far into a record at the head. `own_tail`
 * makes the record its own tail (an unmount record after a checkpoint);
 * otherwise it names the first record the log has open, if any. */
static int emit(struct xfs *fs, uint32_t nops, bool own_tail) {
    uint64_t tail = own_tail || !fs->log_open ? head_lsn(fs) : fs->log_open_lsn;
    uint32_t sectors = data_blocks(fs);
    if (sectors > XLOG_DATA_MAX_BB || 1u + sectors > log_blocks(fs)) {
        return KERR_NOTSUP; /* a roundoff past one header's reach: a striped log */
    }
    xfs_step(XFS_STEP_LOG_PACK);
    put_header(fs, sectors, nops, tail);
    pack_cycles(fs, sectors);
    xfs_step(XFS_STEP_LOG_SEAL);
    seal(fs, sectors);
    xfs_step(XFS_STEP_LOG_STORE);
    return flush_record(fs, sectors);
}

/* Starts a record: nothing in the buffer, padding included. */
static void begin_record(const struct xfs *fs) {
    zero(record_of(fs), XFS_RECORD_MAX_BYTES);
    (*used_of(fs)) = 0;
}

/* The unmount record, which says the filesystem was put down properly: the
 * same shape the formatter writes, its own tail, and it closes the log —
 * nothing before it is needed by a replay. Only ever written once the
 * blocks the log's records describe are on the device. */
static int write_unmount(struct xfs *fs) {
    uint8_t magic[8];
    int rc;
    begin_record(fs);
    zero(magic, sizeof magic);
    put_be16(magic, XLOG_UNMOUNT_MAGIC);
    rc = put_op(fs, XLOG_UNMOUNT_TID, XLOG_UNMOUNT_TRANS, magic, sizeof magic);
    rc = rc != KERR_OK ? rc : emit(fs, 1, true);
    if (rc == KERR_OK) {
        fs->log_open = false;
    }
    return rc;
}

/* The log's blocks in its cache's own block numbers: the whole of an
 * external log's device, or the run inside this filesystem. */
static void log_range(const struct xfs *fs, uint64_t *lba, uint64_t *count) {
    uint32_t bs = fs->log_cache->dev->block_size;
    *lba = fs->log_base / bs;
    *count = (log_blocks(fs) * XLOG_SECTOR + bs - 1u) / bs;
}

/* Writes the log's dirty blocks, and only those, and flushes the device:
 * the write-ahead half of a checkpoint. */
static int flush_log(struct xfs *fs) {
    uint64_t lba, count;
    if (fs->log_cache == NULL) {
        return KERR_OK; /* a detached log: the filesystem is not writable */
    }
    log_range(fs, &lba, &count);
    return bcache_flush_range(fs->log_cache, lba, count);
}

void xfs_log_order_writes(struct xfs *fs) {
    uint64_t lba, count;
    if (fs->log_cache == NULL) {
        return;
    }
    log_range(fs, &lba, &count);
    /* A log the superblock places past the device is not a range to order
     * by; the log check refuses it on its own terms. */
    if (count > UINT32_MAX || !blockdev_in_range(fs->log_cache->dev, lba, (uint32_t)count)) {
        count = 0;
    }
    bcache_set_write_ahead(fs->log_cache, lba, count);
}

/* Puts an unmount record at the head and on the device, which is what
 * makes the log clean.
 *
 * Exposed for replay: once it has applied everything the log held — and
 * flushed it in place — the log must stop saying so, otherwise the next
 * mount replays the same transactions again. */
int xfs_log_mark_clean(struct xfs *fs) {
    int rc = write_unmount(fs);
    return rc != KERR_OK ? rc : flush_log(fs);
}

static void (*step_hook)(uint32_t step);

void xfs_set_step_hook(void (*hook)(uint32_t step)) {
    step_hook = hook;
}

void xfs_step(uint32_t which) {
    if (step_hook != NULL) {
        step_hook(which);
    }
}

/* Says which part of a checkpoint begins; 0 when it is over. */
static void step(uint32_t which) {
    xfs_step(which);
}

/* The checkpoint's second half, once the log and the blocks are on the
 * device: the transactions let go and the log closed. */
static int close_the_log(struct xfs *fs) {
    step(XFS_STEP_LET_GO);
    xfs_txn_checkpointed(fs); /* nothing the log holds will be replayed over what is in place */
    if (fs->skip_unmount_record) {
        fs->log_open = false; /* in place now: the next record is its own tail */
        return KERR_OK;
    }
    step(XFS_STEP_CLOSE);
    return xfs_log_mark_clean(fs);
}

/* The device the contents live on told to keep what it has. */
static int flush_the_contents_device(struct xfs *fs) {
    return fs->cache->dev->read_only ? KERR_OK : fs->cache->dev->flush(fs->cache->dev->self);
}

/* **What an `fsync` needs, and no more** (plan K6.5): the log on the device,
 * then files' contents. The blocks the log describes stay in the cache for
 * the next checkpoint, and the log stays open: a checkpoint less its writes
 * in place and its closing record.
 *
 * **The log first, as a checkpoint has it.** Contents ahead of the log was
 * tried twice (2026-12-24, and again here on 2026-12-25 before this note was
 * read): a block a removed file gave up and a new file took would get the new
 * file's data while the removal is still only in memory, and a power cut then
 * brings the old file back holding the new one's data. The other order leaves
 * a shorter harm, a file not yet acknowledged whose new blocks hold what was
 * there before. A realtime volume's contents go whole. */
int xfs_log_force(struct xfs *fs) {
    int rc = xfs_txn_flush(fs); /* the operations that waited are what is being asked for */
    step(XFS_STEP_LOG);
    rc = rc != KERR_OK ? rc : flush_log(fs);
    step(XFS_STEP_BLOCKS);
    if (rc == KERR_OK && fs->rt_cache != NULL) {
        rc = bcache_flush(fs->rt_cache);
    }
    rc = rc != KERR_OK ? rc : bcache_write_where(fs->cache, xfs_txn_is_contents, fs);
    rc = rc != KERR_OK ? rc : flush_the_contents_device(fs);
    step(XFS_STEP_NONE);
    return rc;
}

int xfs_log_checkpoint(struct xfs *fs) {
    int rc = xfs_txn_flush(fs); /* the operations that waited: into the log before any block goes in place */
    step(XFS_STEP_LOG);
    rc = rc != KERR_OK ? rc : flush_log(fs);
    step(XFS_STEP_BLOCKS);
    rc = rc != KERR_OK ? rc : bcache_flush(fs->cache);
    rc = rc != KERR_OK || !fs->log_open ? rc : close_the_log(fs);
    step(XFS_STEP_NONE);
    return rc;
}

/* Basic blocks the log holds that a replay may still need: from the first
 * open record to the head; none when the log is closed. */
static uint64_t ring_in_use(const struct xfs *fs) {
    uint64_t blocks = log_blocks(fs);
    uint64_t head = (uint64_t)fs->log_cycle * blocks + fs->log_head;
    uint64_t tail = (fs->log_open_lsn >> 32) * blocks + (fs->log_open_lsn & 0xffffffffu);
    return fs->log_open ? head - tail : 0;
}

/* **The head must not run over the tail.** Records since the last
 * checkpoint are what a replay needs, so once they and the largest next
 * transaction plus an unmount record would not fit, a checkpoint is taken
 * first; the log is closed after it, so the next record is its own tail
 * and nothing behind the head is needed. (A log smaller than the reserve —
 * the unit tests' — checkpoints before every transaction but the first.) */
static int make_room(struct xfs *fs, uint32_t records) {
    uint32_t unit = fs->log_roundoff == 0 ? 1u : fs->log_roundoff;
    uint64_t reserve = (uint64_t)(records + 1u) * (1u + XLOG_DATA_MAX_BB + unit);
    if (!fs->log_open ||
        (ring_in_use(fs) + reserve <= log_blocks(fs) && fs->log_open_txns < XFS_LOG_TXNS_MAX)) {
        return KERR_OK;
    }
    return xfs_log_checkpoint(fs);
}

/* One inode item: the format header that says which inode and which parts
 * of it, then the core itself. Two operations, as its ilf_size says. */
static int put_inode_item(const struct xfs *fs, const struct xfs_log_inode_item *item) {
    uint8_t ilf[ILF_STRUCT_SIZE];
    uint8_t logged[XFS_LOG_DINODE_SIZE];
    int rc;
    zero(ilf, sizeof ilf);
    put_le16(ilf + ILF_TYPE, XFS_LI_INODE);
    put_le16(ilf + ILF_SIZE, 2);
    put_le32(ilf + ILF_FIELDS, XFS_ILOG_CORE);
    put_le64(ilf + ILF_INO, item->ino);
    put_le64(ilf + ILF_BLKNO, item->chunk_block * (fs->blocksize / XLOG_SECTOR));
    put_le32(ilf + ILF_LEN, fs->blocksize / XLOG_SECTOR);
    put_le32(ilf + ILF_BOFFSET, item->boffset);
    rc = put_op(fs, fs->log_tid, 0, ilf, sizeof ilf);
    log_dinode_from_disk(logged, item->core, fs->dinode_size);
    return rc != KERR_OK ? rc : put_op(fs, fs->log_tid, 0, logged, XFS_LOG_DINODE_SIZE);
}

/* A transaction's opening: room in the ring, then the start operation and
 * the header naming how many items follow. */
/* The next transaction's id: one more than the last, started from where the
 * head stands when a mount writes its first, and never the unmount record's. */
static void next_tid(struct xfs *fs) {
    if (fs->log_tid == 0) {
        fs->log_tid = XFS_LOG_TID_SEED ^ (uint32_t)(head_lsn(fs) * 0x9e3779b1u);
    }
    fs->log_tid++;
    if (fs->log_tid == 0 || fs->log_tid == XLOG_UNMOUNT_TID) {
        fs->log_tid++;
    }
}

/* A transaction's opening: room in the ring for `records` records of it,
 * then the start operation and the header naming how many items follow. */
static int open_txn_of(struct xfs *fs, uint32_t items, uint32_t records) {
    uint8_t thdr[TRANS_HDR_SIZE];
    int rc = make_room(fs, records);
    if (rc != KERR_OK) {
        return rc;
    }
    next_tid(fs);
    begin_record(fs);
    zero(thdr, sizeof thdr);
    put_le32(thdr + TRANS_HDR_MAGIC, XFS_TRANS_HEADER_MAGIC);
    put_le32(thdr + TRANS_HDR_TYPE, XFS_TRANS_SETATTR_SIZE);
    put_le32(thdr + TRANS_HDR_TID, fs->log_tid);
    put_le32(thdr + TRANS_HDR_NUM_ITEMS, items);
    rc = put_op(fs, fs->log_tid, XLOG_START_TRANS, NULL, 0);
    return rc != KERR_OK ? rc : put_op(fs, fs->log_tid, 0, thdr, sizeof thdr);
}

static int open_txn(struct xfs *fs, uint32_t items) {
    return open_txn_of(fs, items, 1u);
}

/* The log has a record at `lsn` whose blocks are not in place: the first
 * such since it was clean is the tail every later record names. */
static void note_open(struct xfs *fs, uint64_t lsn) {
    if (!fs->log_open) {
        fs->log_open = true;
        fs->log_open_lsn = lsn;
        fs->log_open_txns = 0;
    }
}

/* Its close: the commit (unless a test leaves it off) and the record —
 * framed by three operations, two without the commit. **No unmount record
 * follows**: the transaction's in-place blocks are still in the cache, so
 * the log stays dirty — open, from the first such record — until a
 * checkpoint has written them. A crash before that is replayed. */
static int close_txn(struct xfs *fs, int rc, uint32_t item_ops) {
    uint64_t lsn = head_lsn(fs);
    if (!fs->skip_commit_record) {
        rc = rc != KERR_OK ? rc : put_op(fs, fs->log_tid, XLOG_COMMIT_TRANS, NULL, 0);
    }
    rc = rc != KERR_OK ? rc : emit(fs, (fs->skip_commit_record ? 2u : 3u) + item_ops, false);
    fs->skip_commit_record = false;
    if (rc == KERR_OK) {
        note_open(fs, lsn);
        fs->log_open_txns++;
    }
    return rc;
}

int xfs_log_inodes(struct xfs *fs, const struct xfs_log_inode_item *items, uint32_t n) {
    int rc;
    if (n == 0 || n > XFS_LOG_MAX_ITEMS) {
        return KERR_INVAL;
    }
    if (xfs_txn_open(fs)) {
        /* Inside an operation the inode's block is in the transaction whole
         * (xfs_txn.c): a record of the core alone, written now, would be an
         * older image than the block that follows it, and one the replay
         * could put back over an inode changed in place since. */
        return KERR_OK;
    }
    rc = xfs_txn_flush(fs); /* in the order things happened: the operations that waited first */
    rc = rc != KERR_OK ? rc : open_txn(fs, n);
    for (uint32_t i = 0; rc == KERR_OK && i < n; i++) {
        rc = put_inode_item(fs, &items[i]);
    }
    return close_txn(fs, rc, 2u * n);
}

int xfs_log_regions(struct xfs *fs, const struct xfs_log_region *regions, uint32_t nregions,
                    uint32_t items) {
    int rc;
    if (nregions == 0 || items == 0 || items > nregions) {
        return KERR_INVAL;
    }
    rc = xfs_txn_flush(fs);
    rc = rc != KERR_OK ? rc : open_txn(fs, items);
    for (uint32_t i = 0; rc == KERR_OK && i < nregions; i++) {
        rc = put_op(fs, fs->log_tid, 0, regions[i].data, regions[i].len);
    }
    return close_txn(fs, rc, nregions);
}

/* ── whole blocks (plan K6.2) ──────────────────────────────────────────── */

/* Which of a block's 128-byte chunks go into the log: every one when nothing is known of what the log has
 * of it (`before` NULL), those that differ from `before` otherwise. How many are set; `*runs` the runs of
 * set bits, each of which is a region. */
static uint32_t chunk_map(const struct xfs *fs, const uint8_t *now, const uint8_t *before, uint32_t *map, uint32_t *runs) {
    uint32_t bs = fs->cache->dev->block_size, chunks = bs / BLF_CHUNK, set = 0;
    bool in_run = false;
    *runs = 0;
    for (uint32_t w = 0; w < XFS_LOG_BLF_WORDS_MAX; w++) {
        map[w] = 0;
    }
    for (uint32_t i = 0; i < chunks; i++) {
        bool differs = before == NULL || __builtin_memcmp(now + i * BLF_CHUNK, before + i * BLF_CHUNK, BLF_CHUNK) != 0;
        if (differs) {
            map[i / 32u] |= (uint32_t)1 << (i % 32u);
            set++;
            *runs += in_run ? 0u : 1u;
        }
        in_run = differs;
    }
    return set;
}

/* A buffer item's format for one cache block with the chunks of `map` logged, in `runs` regions: its length
 * in bytes. */
static uint32_t put_buf_format(const struct xfs *fs, uint8_t *blf, uint64_t block, const uint32_t *map, uint32_t runs) {
    uint32_t bs = fs->cache->dev->block_size, chunks = bs / BLF_CHUNK, words = (chunks + 31u) / 32u;
    zero(blf, BLF_DATA_MAP + words * 4u);
    put_le16(blf, XFS_LI_BUF);
    put_le16(blf + BLF_SIZE, (uint16_t)(1u + runs)); /* the format and a region for each run of chunks */
    put_le16(blf + BLF_LEN, (uint16_t)(bs / XLOG_SECTOR));
    put_le64(blf + BLF_BLKNO, block * (bs / XLOG_SECTOR));
    put_le32(blf + BLF_MAP_SIZE, words);
    for (uint32_t w = 0; w < words; w++) {
        put_le32(blf + BLF_DATA_MAP + w * 4u, map[w]);
    }
    return BLF_DATA_MAP + words * 4u;
}

/* Each run of the map's chunks as an operation of its own. */
static int put_the_runs(struct xfs *fs, const uint8_t *data, const uint32_t *map) {
    uint32_t chunks = fs->cache->dev->block_size / BLF_CHUNK, start = 0;
    int rc = KERR_OK;
    while (rc == KERR_OK && start < chunks) {
        uint32_t end;
        if ((map[start / 32u] & ((uint32_t)1 << (start % 32u))) == 0) {
            start++;
            continue;
        }
        end = start;
        while (end < chunks && (map[end / 32u] & ((uint32_t)1 << (end % 32u))) != 0) {
            end++;
        }
        rc = put_op(fs, fs->log_tid, 0, data + start * BLF_CHUNK, (end - start) * BLF_CHUNK);
        start = end;
    }
    return rc;
}

static uint64_t *chunk_counts(struct xfs *fs, bool spared) {
    struct xfs_txn *t = &xfs_scratch_of(fs)->txn;
    return spared ? &t->chunks_spared : &t->chunks_logged;
}

/* One block as an item of the open transaction: its format, then the chunks that changed since `before` (all
 * of them when it is NULL), as they stand in the cache. `*ops` the operations it took: none for a block with
 * nothing changed, which is left out. */
static int put_buffer(struct xfs *fs, uint64_t block, const uint8_t *before, uint32_t *ops) {
    uint8_t blf[BLF_DATA_MAP + XFS_LOG_BLF_WORDS_MAX * 4u];
    uint32_t map[XFS_LOG_BLF_WORDS_MAX], runs = 0, set, len;
    struct bbuf *b;
    int rc = bcache_get(fs->cache, block, &b);
    *ops = 0;
    if (rc != KERR_OK) {
        return rc;
    }
    set = chunk_map(fs, b->data, before, map, &runs);
    *chunk_counts(fs, false) += set;
    *chunk_counts(fs, true) += fs->cache->dev->block_size / BLF_CHUNK - set;
    if (set != 0) {
        len = put_buf_format(fs, blf, block, map, runs);
        rc = put_op(fs, fs->log_tid, 0, blf, len);
        rc = rc != KERR_OK ? rc : put_the_runs(fs, b->data, map);
        *ops = 1u + runs;
    }
    bcache_put(fs->cache, b);
    return rc;
}

/* What a record may hold of operations before one more buffer, and the
 * commit after it, would not fit under one header with its padding. */
static bool buffer_fits(const struct xfs *fs) {
    uint32_t unit = fs->log_roundoff == 0 ? 1u : fs->log_roundoff;
    uint32_t bs = fs->cache->dev->block_size;
    uint32_t one = 3u * XLOG_OP_HDR_SIZE + BLF_DATA_MAP + XFS_LOG_BLF_WORDS_MAX * 4u + bs;
    return *used_of(fs) + one <= (XLOG_DATA_MAX_BB - unit) * XLOG_SECTOR;
}

/* How many records n buffers take, at the least one buffer a record. */
static uint32_t records_for(const struct xfs *fs, uint32_t n) {
    uint32_t bs = fs->cache->dev->block_size;
    uint32_t a_record = (XLOG_DATA_MAX_BB - 8u) * XLOG_SECTOR / (bs + 128u);
    return n / (a_record == 0 ? 1u : a_record) + 2u;
}

/* A record of the open transaction that is not its last: written, and the
 * next one begun. `*ops` is the operations in the record. */
static int next_record(struct xfs *fs, uint32_t *ops, uint64_t first_lsn) {
    int rc = emit(fs, *ops, false);
    if (rc == KERR_OK) {
        note_open(fs, first_lsn); /* the records that follow name the transaction's first as their tail */
        begin_record(fs);
        *ops = 0;
    }
    return rc;
}

/* A cancel item: the format alone, flagged, for one cache block. */
static int put_cancel(struct xfs *fs, uint64_t block) {
    uint8_t blf[BLF_DATA_MAP + XFS_LOG_BLF_WORDS_MAX * 4u];
    uint32_t none[XFS_LOG_BLF_WORDS_MAX] = {0};
    uint32_t len = put_buf_format(fs, blf, block, none, 0);
    put_le16(blf + BLF_SIZE, 1); /* no data follows */
    put_le16(blf + BLF_FLAGS, XFS_BLF_CANCEL);
    zero(blf + BLF_DATA_MAP, len - BLF_DATA_MAP);
    return put_op(fs, fs->log_tid, 0, blf, len);
}

/* The transaction's last record: its commit (unless a test leaves it off). */
static int last_record(struct xfs *fs, uint32_t ops, uint64_t first_lsn) {
    bool cut = fs->skip_commit_record;
    int rc = cut ? KERR_OK : put_op(fs, fs->log_tid, XLOG_COMMIT_TRANS, NULL, 0);
    rc = rc != KERR_OK ? rc : emit(fs, ops + (cut ? 0u : 1u), false);
    fs->skip_commit_record = false;
    if (rc == KERR_OK) {
        note_open(fs, first_lsn);
        fs->log_open_txns++;
    }
    return rc;
}

int xfs_log_transaction(struct xfs *fs, const uint64_t *cancels, uint32_t ncancel,
                        const uint64_t *blocks, uint32_t n) {
    return xfs_log_transaction_from(fs, cancels, ncancel, blocks, n, NULL);
}

int xfs_log_transaction_from(struct xfs *fs, const uint64_t *cancels, uint32_t ncancel, const uint64_t *blocks,
                             uint32_t n, const uint8_t *const *before) {
    uint32_t bs = fs->cache->dev->block_size, ops = 2, records = records_for(fs, n + ncancel / 32u);
    uint64_t first_lsn;
    int rc;
    if (n + ncancel == 0 || bs % BLF_CHUNK != 0 || bs / BLF_CHUNK > XFS_LOG_BLF_WORDS_MAX * 32u ||
        records * (1u + XLOG_DATA_MAX_BB) + 2u >= log_blocks(fs)) {
        return n + ncancel == 0 ? KERR_INVAL : KERR_2BIG; /* more than the log can hold open at once */
    }
    rc = open_txn_of(fs, n + ncancel, records);
    first_lsn = head_lsn(fs);
    for (uint32_t i = 0; rc == KERR_OK && i < ncancel + n; i++) {
        if (!buffer_fits(fs)) {
            rc = next_record(fs, &ops, first_lsn);
        }
        if (rc == KERR_OK && i < ncancel) {
            rc = put_cancel(fs, cancels[i]);
            ops += 1u;
        } else if (rc == KERR_OK) {
            uint32_t took = 0;
            rc = put_buffer(fs, blocks[i - ncancel], before != NULL ? before[i - ncancel] : NULL, &took);
            ops += took;
        }
    }
    return rc != KERR_OK ? rc : last_record(fs, ops, first_lsn);
}

int xfs_log_buffers(struct xfs *fs, const uint64_t *blocks, uint32_t n) {
    return xfs_log_transaction(fs, NULL, 0, blocks, n);
}
