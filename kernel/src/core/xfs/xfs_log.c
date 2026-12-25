#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"
#include "lib/crc32c.h"

/* The clean-log check.
 *
 * A log is clean when the newest thing in it is an unmount record: nothing
 * happened after the filesystem was last put down properly. Anything else
 * means the metadata on disk is older than the log, and reading it would be
 * reading a filesystem that is not there — so the mount is refused, and
 * Linux's xfs_repair is what fixes it until recovery is implemented (P9.4).
 *
 * Finding the newest record cheaply matters: the log of a 512 MiB
 * filesystem is 64 MiB, and over a network block device a linear scan would
 * be thousands of round trips. The log is a circular buffer written in
 * 512-byte basic blocks, and **the first word of every basic block carries
 * the cycle number** (a record header's own first word is its magic, with
 * the cycle just after it). So the blocks of the current cycle form a prefix
 * of the log, the head is the first block that is not in it, and that
 * boundary can be found by bisection in about seventeen reads.
 *
 * From the head, the newest record header is a few blocks back — an unmount
 * record is two basic blocks long — so a short backward scan finds it.
 */

/* How far back from the head to look for the newest record header. An
 * unmount record is one header block plus one data block; a generous
 * window still costs nothing. */
#define LOG_LOOKBACK_BB 64u

/* One basic block, shared by every step of the check: the volume's scratch,
 * because a 512-byte buffer per frame put the check over the kernel's 1 KiB
 * stack limit (CLAUDE.md §10). Checking one volume's log is not reentrant,
 * which mounting it is not either. */
static uint8_t *log_sector(const struct xfs *fs) {
    return xfs_scratch_of(fs)->log_sector;
}

/* One basic block of the log, into buf (XLOG_SECTOR bytes).
 *
 * **`logstart` is an AG-encoded block number, not a linear one.** It packs
 * the allocation group into its high bits — the same encoding as an inode
 * number — so it has to go through `xfs_fsb_to_block` like every other
 * fsblock. This read path multiplied the raw value instead, while the log
 * *write* path in the same filesystem already converted it: the two halves
 * disagreed about where the log was.
 *
 * It is invisible on any filesystem whose log sits in AG 0, because there
 * the encoding is the identity, and it does not fail loudly when it is
 * wrong — it reads some other part of the card. On a 7.6 GiB card whose log
 * landed in AG 2 it read 4 GiB too far, into never-written flash, and
 * 0xffffffff came back as a cycle number. The card before it had its log
 * read at a wrong offset too and mounted anyway, because the bytes there
 * were zero and zero means "this log was never written". */
static int read_bb(struct xfs *fs, uint64_t bb, uint8_t *buf) {
    if (fs->log_cache == NULL) {
        return KERR_NODEV; /* an external log whose device is not attached */
    }
    return bcache_pread(fs->log_cache, fs->log_base + bb * XLOG_SECTOR, buf, XLOG_SECTOR);
}

/* The cycle a basic block belongs to, or 0 when it has never been written.
 * A record header keeps its magic in the first word and the cycle in the
 * second; every other block has the cycle in the first. */
static uint32_t bb_cycle(const uint8_t *bb) {
    uint32_t first = xfs_be32(bb + XLOG_REC_MAGIC);
    return first == XLOG_MAGIC ? xfs_be32(bb + XLOG_REC_CYCLE) : first;
}

/* The first basic block that is not part of cycle, by bisection over the
 * prefix that is. The log's blocks of one cycle are contiguous from zero,
 * so the predicate is monotone and this is well defined. */
static int find_head(struct xfs *fs, uint64_t blocks, uint32_t cycle, uint64_t *head) {
    uint64_t low = 0, high = blocks; /* [low, high): low is in the cycle, high is not */
    while (high - low > 1u) {
        uint64_t mid = low + (high - low) / 2u;
        int rc = read_bb(fs, mid, log_sector(fs));
        if (rc != KERR_OK) {
            return rc;
        }
        if (bb_cycle(log_sector(fs)) == cycle) {
            low = mid;
        } else {
            high = mid;
        }
    }
    *head = high;
    return KERR_OK;
}

/* True when the record header at bb is one, and belongs to cycle. */
static bool is_record_header(const uint8_t *bb, uint32_t cycle) {
    return xfs_be32(bb + XLOG_REC_MAGIC) == XLOG_MAGIC && xfs_be32(bb + XLOG_REC_CYCLE) == cycle &&
           xfs_be32(bb + XLOG_REC_LEN) >= XLOG_OP_HDR_SIZE;
}

/* True when the operation that follows a record header is the unmount
 * transaction.
 *
 * The operation header is big-endian, so its client and flags are read
 * plainly; the payload's magic is written in the **host's** byte order by
 * whoever wrote the log, so both orders are accepted. The flag is the real
 * evidence and the magic is the cross-check. */
static bool is_unmount_op(const uint8_t *op, uint32_t len) {
    uint16_t magic;
    if (len < XLOG_OP_HDR_SIZE + 2u) {
        return false;
    }
    if (op[XLOG_OP_CLIENTID] != XLOG_CLIENT_LOG || (op[XLOG_OP_FLAGS] & XLOG_UNMOUNT_TRANS) == 0) {
        return false;
    }
    magic = xfs_be16(op + XLOG_OP_HDR_SIZE);
    return magic == XLOG_UNMOUNT_MAGIC || magic == (uint16_t)((XLOG_UNMOUNT_MAGIC >> 8) |
                                                             (XLOG_UNMOUNT_MAGIC << 8));
}

/* Reads the record whose header is at bb and says whether it is an unmount
 * record. Its single operation follows the 512-byte header. */
static int record_is_unmount(struct xfs *fs, uint64_t bb, bool *unmount) {
    int rc = read_bb(fs, bb, log_sector(fs));
    if (rc != KERR_OK) {
        return rc;
    }
    if (xfs_be32(log_sector(fs) + XLOG_REC_NUM_OPS) != 1u) {
        *unmount = false; /* an unmount record carries exactly one operation */
        return KERR_OK;
    }
    rc = read_bb(fs, bb + 1u, log_sector(fs)); /* the header is read out: reuse it */
    if (rc != KERR_OK) {
        return rc;
    }
    *unmount = is_unmount_op(log_sector(fs), XLOG_SECTOR);
    return KERR_OK;
}

/* Walks back from the head to the newest record header. */
static int find_newest_record(struct xfs *fs, uint64_t head, uint32_t cycle, uint64_t *at) {
    for (uint64_t back = 1u; back <= LOG_LOOKBACK_BB && back <= head; back++) {
        uint64_t candidate = head - back;
        int rc = read_bb(fs, candidate, log_sector(fs));
        if (rc != KERR_OK) {
            return rc;
        }
        if (is_record_header(log_sector(fs), cycle)) {
            *at = candidate;
            return KERR_OK;
        }
    }
    return KERR_NOENT;
}

/* The newest record in a log whose every block carries the same cycle.
 *
 * The bisection above cannot find a head here, and the reason is worth
 * stating because it looks like a contradiction: it searches for the first
 * block that is **not** in the current cycle, and `mkfs` stamps the *whole*
 * log with cycle 1 — so the honest answer is "the end of the log", where
 * there is no record within any sensible lookback. A freshly made card that
 * has never been mounted hides this, because its first block reads cycle 0
 * and the check takes the "never written" exit; the first card formatted for
 * this project did exactly that and mounted, and the first card with files
 * on it did not.
 *
 * The records are contiguous from block 0 in this case, and each header
 * carries its own length, so the newest is reached by stepping from record
 * to record: as many steps as there are records, not as many as the log has
 * blocks. */
static int walk_to_newest(struct xfs *fs, uint64_t blocks, uint32_t cycle, uint64_t *at) {
    uint64_t bb = 0;
    bool any = false;
    while (bb < blocks) {
        int rc = read_bb(fs, bb, log_sector(fs));
        if (rc != KERR_OK) {
            return rc;
        }
        if (!is_record_header(log_sector(fs), cycle)) {
            break;
        }
        *at = bb;
        any = true;
        bb += xfs_log_record_blocks(log_sector(fs));
    }
    return any ? KERR_OK : KERR_NOENT;
}

/* The newest record, by whichever search the log's shape allows.
 *
 * A log that has wrapped partway has a cycle boundary to bisect for; one
 * stamped uniformly does not, and the two are told apart by the only
 * evidence available — whether the last block belongs to the same cycle as
 * the first. */
static int find_newest(struct xfs *fs, uint64_t blocks, uint32_t cycle, uint64_t *newest) {
    uint64_t head = 0;
    int rc = read_bb(fs, blocks - 1u, log_sector(fs));
    if (rc != KERR_OK) {
        return rc;
    }
    if (bb_cycle(log_sector(fs)) == cycle) {
        return walk_to_newest(fs, blocks, cycle, newest);
    }
    rc = find_head(fs, blocks, cycle, &head);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = find_newest_record(fs, head, cycle, newest);
    if (rc == KERR_NOENT) {
        kprintf("xfs: the log's head at %u has no record before it\n", (uint32_t)head);
    }
    return rc;
}

uint64_t xfs_log_record_blocks(const uint8_t *hdr) {
    uint32_t size = xfs_be32(hdr + XLOG_REC_SIZE);
    uint32_t len = xfs_be32(hdr + XLOG_REC_LEN);
    uint32_t hblks = xfs_be32(hdr + XLOG_REC_VERSION) == 2u && size > XLOG_HEADER_CYCLE_SIZE
                         ? (size + XLOG_HEADER_CYCLE_SIZE - 1u) / XLOG_HEADER_CYCLE_SIZE
                         : 1u;
    return hblks + (len + XLOG_SECTOR - 1u) / XLOG_SECTOR;
}

/* Where the log goes on after its newest record, in a log of `blocks`: the
 * block after it, in the cycle after it when it reached the end; and the
 * tail it names, which is where recovery would begin. */
static int take_position(struct xfs *fs, uint64_t newest, uint64_t blocks, uint32_t cycle) {
    uint64_t next;
    int rc = read_bb(fs, newest, log_sector(fs));
    if (rc != KERR_OK) {
        return rc;
    }
    (void)cycle;
    cycle = xfs_be32(log_sector(fs) + XLOG_REC_CYCLE); /* the record's own: the same, but for a record stepped back to */
    next = newest + xfs_log_record_blocks(log_sector(fs));
    fs->log_last = newest;
    fs->log_tail = xfs_be64(log_sector(fs) + XLOG_REC_TAIL_LSN) & 0xffffffffu;
    fs->log_cycle = next >= blocks ? cycle + 1u : cycle;
    fs->log_head = next >= blocks ? next - blocks : next;
    return fs->log_tail < blocks ? KERR_OK : KERR_IO;
}

/* A log nothing has written: the first record goes at block 0, cycle 1. */
static void fresh_position(struct xfs *fs) {
    fs->log_head = 0;
    fs->log_tail = 0;
    fs->log_last = 0;
    fs->log_cycle = 1;
}

/* ── records that did not reach the device whole (plan K6.4) ─────────────
 *
 * A record is a header block and its data blocks, written a block at a
 * time; the power can go between any two. The header of such a record is
 * there and looks like any other, so the search above takes it for the
 * newest, and a replay then reads the blocks that never arrived: whatever
 * the log held there a cycle ago.
 *
 * So a dirty log is walked from its tail, and **each record must be whole**:
 * every data block stamped with the record's cycle (as `pack_cycles` stamps
 * them), and the checksum right when it carries one. The log ends at the
 * first record that is not. Nothing of that record's transaction was ever
 * written in place (the log goes first), so nothing is lost but what the
 * power cut interrupted. What lies past it is then stamped over, so that the
 * next search does not find its headers again. */

/* A record's checksum with `header` bytes of its header counted (the
 * checksum field already zeroed): over those and then the record's own
 * length of data, which Linux does not always round up to whole blocks. */
static uint32_t sum_of(const uint8_t *rec, uint32_t header) {
    uint32_t crc = crc32c_update(CRC32C_SEED, rec, header);
    return ~crc32c_update(crc, rec + XLOG_REC_HDR_SIZE, xfs_be32(rec + XLOG_REC_LEN));
}

/* The record at `bb`, read whole into the volume's scratch: false when its
 * header is none, a data block is of another cycle, or the checksum fails.
 * A record larger than one header describes is taken on trust, as before. */
static int record_is_whole(struct xfs *fs, uint64_t bb, uint64_t blocks, bool *whole, uint64_t *next) {
    uint8_t *rec = xfs_scratch_of(fs)->replay_record;
    uint32_t sectors, cycle, stored;
    int rc = read_bb(fs, bb, rec);
    *whole = false;
    if (rc != KERR_OK || xfs_be32(rec + XLOG_REC_MAGIC) != XLOG_MAGIC) {
        return rc;
    }
    sectors = (xfs_be32(rec + XLOG_REC_LEN) + XLOG_SECTOR - 1u) / XLOG_SECTOR;
    *next = (bb + xfs_log_record_blocks(rec)) % blocks;
    if (sectors > XLOG_DATA_MAX_BB || xfs_log_record_blocks(rec) != 1u + sectors) {
        *whole = true;
        return KERR_OK;
    }
    cycle = xfs_be32(rec + XLOG_REC_CYCLE);
    for (uint32_t i = 0; i < sectors; i++) {
        uint8_t *sector = rec + XLOG_REC_HDR_SIZE + i * XLOG_SECTOR;
        rc = read_bb(fs, (bb + 1u + i) % blocks, sector);
        if (rc != KERR_OK || xfs_be32(sector) != cycle + (bb + 1u + i >= blocks ? 1u : 0u)) {
            return rc;
        }
    }
    stored = (uint32_t)rec[XLOG_REC_CRC] | (uint32_t)rec[XLOG_REC_CRC + 1u] << 8 |
             (uint32_t)rec[XLOG_REC_CRC + 2u] << 16 | (uint32_t)rec[XLOG_REC_CRC + 3u] << 24;
    rec[XLOG_REC_CRC] = rec[XLOG_REC_CRC + 1u] = rec[XLOG_REC_CRC + 2u] = rec[XLOG_REC_CRC + 3u] = 0;
    *whole = stored == 0 || stored == sum_of(rec, XLOG_REC_STRUCT_PADDED) ||
             stored == sum_of(rec, XLOG_REC_STRUCT); /* 0: a log without checksums (v4) */
    return KERR_OK;
}

/* Stamps the basic blocks from `from` up to (not including) `to`, round the
 * ring, as blocks the head has not reached in this cycle and nothing else:
 * no header's magic, so no search takes one of them for a record. */
static int stamp_over(struct xfs *fs, uint64_t from, uint64_t to, uint64_t blocks, uint32_t cycle) {
    uint8_t *sector = log_sector(fs);
    int rc = KERR_OK;
    for (uint32_t i = 0; i < XLOG_SECTOR; i++) {
        sector[i] = 0;
    }
    for (uint64_t bb = from; rc == KERR_OK && bb != to; bb = (bb + 1u) % blocks) {
        /* **The cycle before the one the log is in there**: what a block the head has not
         * reached yet carries, and how Linux's search and this one know where the head is
         * (zeroes, in a log that has never wrapped). Past the ring's end the log is a cycle on. */
        uint32_t stamp = cycle + (bb < from ? 1u : 0u) - 1u;
        sector[0] = (uint8_t)(stamp >> 24), sector[1] = (uint8_t)(stamp >> 16);
        sector[2] = (uint8_t)(stamp >> 8), sector[3] = (uint8_t)stamp;
        rc = bcache_pwrite(fs->log_cache, fs->log_base + bb * XLOG_SECTOR, sector, XLOG_SECTOR);
    }
    return rc;
}

/* A dirty log's records from the tail on: the head is put back to the first
 * that did not arrive whole, and the rest stamped over. */
static int end_at_the_last_whole_record(struct xfs *fs, uint64_t blocks) {
    uint64_t bb = fs->log_tail, next = 0, last = fs->log_tail, old_head = fs->log_head;
    uint32_t cycle = fs->log_cycle, lap = 0;
    bool whole = true;
    int rc = KERR_OK;
    for (uint64_t guard = 0; rc == KERR_OK && bb != fs->log_head && guard < blocks; guard++) {
        const uint8_t *rec = xfs_scratch_of(fs)->replay_record;
        rc = record_is_whole(fs, bb, blocks, &whole, &next);
        /* **And it must be the record that belongs here**: the one the tail's
         * lap, or the lap after it past the ring's end, put at this block. A
         * record of the lap before is whole too (it was written whole, long
         * ago), and stands exactly where this lap's would have, had the
         * power not gone first. */
        lap = guard == 0 ? xfs_be32(rec + XLOG_REC_CYCLE) : lap;
        if (rc != KERR_OK || !whole || xfs_be32(rec + XLOG_REC_CYCLE) != lap ||
            xfs_be64(rec + XLOG_REC_LSN) != (((uint64_t)lap << 32) | bb)) {
            whole = false;
            break;
        }
        lap += next < bb ? 1u : 0u;
        cycle = lap;
        last = bb;
        bb = next;
    }
    if (rc != KERR_OK || bb == fs->log_head) {
        return rc;
    }
    kprintf("xfs: the log's record at %u did not reach the device whole; the log ends there\n", (uint32_t)bb);
    fs->log_head = bb;
    fs->log_last = last;
    fs->log_cycle = cycle;
    return fs->log_cache->dev->read_only ? KERR_OK : stamp_over(fs, bb, old_head, blocks, cycle);
}

int xfs_log_check(struct xfs *fs) {
    uint64_t blocks = (uint64_t)fs->logblocks * (fs->blocksize / XLOG_SECTOR);
    uint64_t newest = 0;
    uint32_t cycle;
    bool unmount = false;
    int rc;
    if (fs->logblocks == 0) {
        kprintf("xfs: the superblock describes no log at all\n");
        return KERR_INVAL;
    }
    /* **An external log is a configuration, not a defect.** Its device is
     * not named anywhere in the superblock, so until somebody attaches one
     * the log cannot be read — and a log that cannot be read is exactly the
     * situation a dirty log puts the filesystem in: readable, and not to be
     * written. Refusing the mount instead would make a deliberate choice
     * look like a corrupt disk. */
    /* `KERR_NODEV`, not `KERR_DIRTY`: those are different situations and
     * the caller acts differently on them. A dirty log has work in it that
     * can be checked and replayed; a log on an unattached device has
     * nothing that *can* be read, so running the checker would produce a
     * verdict nothing could act on and replaying is not even a question. */
    if (fs->log_cache == NULL) {
        kprintf("xfs: the log is on a separate device, which is not attached\n");
        return KERR_NODEV;
    }
    rc = read_bb(fs, 0, log_sector(fs));
    if (rc != KERR_OK) {
        return rc;
    }
    cycle = bb_cycle(log_sector(fs));
    if (cycle == 0) {
        fresh_position(fs);
        return KERR_OK; /* never written: there is nothing to replay */
    }
    rc = find_newest(fs, blocks, cycle, &newest);
    if (rc == KERR_NOENT) {
        kprintf("xfs: the log carries cycle %u but no record this reader can find\n", cycle);
        return KERR_NOTSUP;
    }
    rc = rc != KERR_OK ? rc : take_position(fs, newest, blocks, cycle);
    if (rc == KERR_OK) {
        rc = record_is_unmount(fs, newest, &unmount);
    }
    if (rc != KERR_OK) {
        return rc;
    }
    if (!unmount) {
        /* **Reported, not refused.** The caller decides what a dirty log
         * means: it checks the filesystem and mounts it read-only if the
         * check is sound, because metadata that is behind the log is a
         * reason not to write and not a reason to be unreadable. */
        kprintf("xfs: the log is dirty (newest record at %u is not an unmount)\n",
                (uint32_t)newest);
        rc = end_at_the_last_whole_record(fs, blocks);
        return rc != KERR_OK ? rc : KERR_DIRTY;
    }
    return KERR_OK;
}
