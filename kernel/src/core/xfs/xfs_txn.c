/* Transactions (plan K6.3): every block an operation changes is in the log,
 * under one commit, before it may be written where it lives.
 *
 * Until this the log carried inode cores only. A directory block, an
 * allocation tree's block, a group's header were changed in the cache and
 * written in place, so that a power cut between two of an operation's blocks
 * left a filesystem that was neither the one before the operation nor the
 * one after, and nothing to put it right but a repair.
 *
 * **How a block gets in.** The cache tells this file of every block marked
 * dirty (`bcache_set_dirty_hook`). Inside an operation (`xfs_txn_begin` ..
 * `xfs_txn_end`) the block is *joined*: held in the cache, so that it cannot
 * be written back, and remembered. When the outermost operation ends, every
 * joined block is logged whole in one transaction (`xfs_log_transaction`)
 * and let go; the cache's write-ahead rule then keeps it behind the log's own
 * blocks on the way to the device. A file's contents are not joined: they are
 * marked with `bcache_dirty_untold`.
 *
 * **A freed block is cancelled.** If a block that the open log has an image
 * of is freed, a later replay would put the image back over whatever the
 * block had become (a file's contents, which no log carries). So freeing one
 * adds a cancel item to the transaction, which voids the earlier images
 * (`xfs_txn_freed`); which blocks the open log has images of is kept in a set
 * that every checkpoint empties.
 *
 * **Operations wait for the log together** (2027-01-01). A record at every operation's end was 145 us of
 * checksums and copies for an operation of 20, and the log then held thousands of images of the same few
 * blocks for the next checkpoint to write (three checkpoints of 215 ms in 1.4 s of making and removing
 * files). An operation that ends leaves its blocks joined; the set is logged as one transaction, each block
 * once as it then is and sealed once (`xfs_txn_flush`), when the log is forced (`fsync`), before a
 * checkpoint (the flusher's, within 2 s), before anything else is logged, when the set has grown to a
 * sixteenth of the log or half of what may be held. **A block an operation freed is kept from the
 * allocator until then** (`busy`, `xfs_txn_busy`): a freed block could otherwise be a file's at once, and a
 * file's contents go to the device with only the log's own blocks ahead of them, so the freeing must be in
 * the log's blocks before the block is anybody's again. (Up to 32 freed runs are kept back; an operation
 * that frees more is logged at its end, and so is one that voids a logged image.)
 * A power cut loses the operations that waited, all of them or none: what the device has is a whole number
 * of operations, as before. `xfs_log_each_operation` is the control.
 *
 * **What is not one transaction.** An operation that changes more blocks
 * than may be held at once (half the cache, 256 at most) is logged in parts
 * (`rolled`): a power cut between two parts replays the first without the
 * second. So is one larger than the whole log (`unlogged`): it is written in
 * place at once. Mounting, replay and repair change blocks outside any
 * operation (`outside`) and write them themselves, as before. */
#include <stddef.h>

#include "core/bcache.h"
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"
#include "lib/crc32c.h"

static struct xfs_txn *txn_of(const struct xfs *fs) {
    return &xfs_scratch_of(fs)->txn;
}

/* Whether a cache block is one of the log's own (an internal log shares the
 * filesystem's cache): those are the log, not what it describes. */
static bool is_log_block(const struct xfs *fs, uint64_t lba) {
    uint32_t bs = fs->cache->dev->block_size;
    uint64_t first = fs->log_base / bs;
    uint64_t count = ((uint64_t)fs->logblocks * fs->blocksize + bs - 1u) / bs;
    return fs->log_cache == fs->cache && lba - first < count;
}

/* How many blocks one transaction may hold: never more than half the cache,
 * so that an operation can still get the blocks it has not touched yet. */
static uint32_t room(const struct xfs *fs) {
    uint32_t half = fs->cache->nslots / 2u;
    return half < XFS_TXN_BLOCKS ? half : XFS_TXN_BLOCKS;
}

/* The slot of the set of logged blocks that `lba` is in, or would go in. */
static uint32_t logged_slot(const struct xfs_txn *t, uint64_t lba) {
    uint32_t at = (uint32_t)((lba * 0x9e3779b97f4a7c15ull) >> 51); /* 13 bits: XFS_TXN_LOGGED_SLOTS */
    while (t->logged[at] != 0 && t->logged[at] != lba + 1u) {
        at = (at + 1u) % XFS_TXN_LOGGED_SLOTS;
    }
    return at;
}

static void note_logged(struct xfs_txn *t, uint64_t lba) {
    uint32_t at = logged_slot(t, lba);
    if (t->logged[at] == 0) {
        t->logged[at] = lba + 1u;
        t->nlogged++;
    }
}

/* Whether a dirty block of the cache is a file's contents: not the log's
 * own, and not one the open log has an image of (those wait for the
 * checkpoint, behind the log). The cache's question for `xfs_force_log`. */
bool xfs_txn_is_contents(void *self, uint64_t lba) {
    const struct xfs *fs = self;
    const struct xfs_txn *t = txn_of(fs);
    return !is_log_block(fs, lba) && t->logged[logged_slot(t, lba)] != lba + 1u;
}

/* The slot a block's last-logged image goes by. */
static uint32_t shadow_slot(uint64_t lba) {
    return (uint32_t)((lba * 0x9e3779b97f4a7c15ull) >> 40) % XFS_TXN_SHADOWS;
}

static bool whole_blocks_only; /* `xfs_log_whole_blocks`: the control */

void xfs_log_whole_blocks(bool on) {
    whole_blocks_only = on;
}

void xfs_txn_chunks(const struct xfs *fs, uint64_t *logged, uint64_t *spared) {
    *logged = txn_of(fs)->chunks_logged, *spared = txn_of(fs)->chunks_spared;
}

static void forget_the_shadows(struct xfs_txn *t) {
    for (uint32_t i = 0; i < XFS_TXN_SHADOWS; i++) {
        t->shadow_of[i] = 0;
    }
}

/* The image the open log has of `lba`, or NULL. */
static const uint8_t *shadow_for(const struct xfs *fs, struct xfs_txn *t, uint64_t lba) {
    uint32_t slot = shadow_slot(lba);
    if (whole_blocks_only || fs->cache->dev->block_size > XFS_TXN_SHADOW_BYTES || t->shadow_of[slot] != lba + 1u) {
        return NULL;
    }
    return t->shadow[slot];
}

/* A block as it has just been logged, kept for the next transaction to log against. */
static void keep_the_shadow(const struct xfs *fs, struct xfs_txn *t, const struct bbuf *b) {
    uint32_t slot = shadow_slot(b->lba), bs = fs->cache->dev->block_size;
    if (bs > XFS_TXN_SHADOW_BYTES) {
        return;
    }
    __builtin_memcpy(t->shadow[slot], b->data, bs);
    t->shadow_of[slot] = b->lba + 1u;
}

void xfs_txn_checkpointed(struct xfs *fs) {
    struct xfs_txn *t = txn_of(fs);
    forget_the_shadows(t);
    for (uint32_t i = 0; t->nlogged != 0 && i < XFS_TXN_LOGGED_SLOTS; i++) {
        t->logged[i] = 0;
    }
    t->nlogged = 0;
}

/* The checksum a block was left owing (`xfs_reseal` inside an operation):
 * computed now, once, over whatever the operation made of the block. */
static void seal(uint8_t *data, uint32_t len, uint32_t at) {
    uint32_t crc;
    for (uint32_t i = 0; i < 4u; i++) {
        data[at + i] = 0;
    }
    crc = crc32c(data, len);
    for (uint32_t i = 0; i < 4u; i++) {
        data[at + i] = (uint8_t)(crc >> (8u * i));
    }
}

/* And the parts of a block that were left owing theirs (an inode among eight, a group's header sector):
 * each once, however many operations changed it while they waited for the log together. */
static void seal_the_parts_owed(struct bbuf *b) {
    uint32_t parts = b->owed_parts;
    b->owed_parts = 0;
    for (uint32_t i = 0; parts != 0 && i < BCACHE_OWED_PARTS; i++) {
        if ((parts & (1u << i)) != 0) {
            seal(b->data + i * b->owed_part_len, b->owed_part_len, b->owed_part_what[i] - 1u);
        }
    }
}

static void seal_what_is_owed(struct bbuf *b, uint32_t len) {
    uint32_t at = b->owed - 1u;
    seal_the_parts_owed(b);
    if (b->owed == 0) {
        return;
    }
    b->owed = 0;
    seal(b->data, len, at);
}

/* Logs what the transaction holds, in one commit, and lets the blocks go. */
static uint64_t txn_blocks_committed, txn_commits;

void xfs_txn_sizes(uint64_t *commits, uint64_t *blocks) {
    *commits = txn_commits, *blocks = txn_blocks_committed;
}

static int commit(struct xfs *fs, struct xfs_txn *t) {
    int rc = KERR_OK;
    if (t->n == 0 && t->ncancel == 0) {
        return KERR_OK;
    }
    t->committing = true;
    xfs_step(XFS_STEP_TXN_SEAL);
    for (uint32_t i = 0; i < t->n; i++) {
        seal_what_is_owed(t->joined[i], fs->cache->dev->block_size);
        t->block[i] = t->joined[i]->lba;
        t->before[i] = shadow_for(fs, t, t->block[i]);
    }
    for (uint32_t i = 0; i < t->ncancel; i++) {
        t->shadow_of[shadow_slot(t->cancel[i])] = 0; /* what the log said of a freed block is void */
    }
    xfs_step(XFS_STEP_TXN_LOG);
    if (xfs_writable(fs) && fs->log_cache != NULL) {
        rc = xfs_log_transaction_from(fs, t->cancel, t->ncancel, t->block, t->n, t->before);
    }
    xfs_step(XFS_STEP_TXN_LET_GO);
    txn_blocks_committed += t->n, txn_commits++;
    for (uint32_t i = 0; rc == KERR_OK && i < t->n; i++) {
        keep_the_shadow(fs, t, t->joined[i]);
    }
    if (rc != KERR_OK) {
        forget_the_shadows(t); /* nothing is known of what the log has now */
    }
    for (uint32_t i = 0; i < t->n; i++) {
        note_logged(t, t->block[i]);
        t->joined[i]->joined = false;
        bcache_put(fs->cache, t->joined[i]);
    }
    t->n = t->ncancel = 0;
    t->nbusy = 0; /* the log has the freeings now: the blocks may be given out */
    t->committing = false;
    if (rc == KERR_2BIG) {
        /* A log too small to hold the transaction (a test's, of a few
         * blocks): the blocks go in place at once, as every operation's did
         * before there were transactions. Not one piece: counted. */
        t->unlogged++;
        rc = xfs_log_checkpoint(fs);
    }
    return rc;
}

/* The set of logged blocks is nearly full: a checkpoint empties it. Only
 * between operations: a checkpoint writes every changed block in place. */
static int checkpoint_if_crowded(struct xfs *fs, struct xfs_txn *t) {
    return t->nlogged > XFS_TXN_LOGGED_SLOTS / 4u * 3u ? xfs_log_checkpoint(fs) : KERR_OK;
}

/* The cache's hook: a block was marked dirty. */
static void joined_hook(void *self, struct bbuf *b) {
    struct xfs_txn *t = self;
    struct xfs *fs = t->fs;
    if (fs == NULL || b->owner != fs->cache || is_log_block(fs, b->lba)) {
        return;
    }
    if (t->depth == 0) {
        t->outside++;
        seal_what_is_owed(b, fs->cache->dev->block_size); /* nothing will end for it: now */
        return;
    }
    t->fs = fs;
    if (b->joined) {
        return; /* held already: a mark on the block, where every change looked through all that is held */
    }
    if (t->n == room(fs)) {
        (void)commit(fs, t); /* in parts: see the top */
        t->rolled++;
    }
    bcache_pin(b);
    b->joined = true;
    t->joined[t->n++] = b;
}

void xfs_txn_attach(struct xfs *fs) {
    struct xfs_txn *t = txn_of(fs);
    forget_the_shadows(t);
    t->fs = fs;
    t->depth = 0;
    t->nbusy = 0;
    bcache_set_dirty_hook(fs->cache, joined_hook, t);
}

static bool each_operation_logged;

void xfs_log_each_operation(bool on) {
    each_operation_logged = on;
}

uint64_t xfs_txn_waited(const struct xfs *fs) {
    return txn_of(fs)->waited;
}

/* Whether the operation that just ended, and those that wait with it, go to the log now (the top). */
static bool logged_now(const struct xfs *fs, const struct xfs_txn *t) {
    uint32_t most = room(fs) / 2u, of_the_log = fs->logblocks / 16u;
    most = of_the_log < most ? of_the_log : most;
    return each_operation_logged || t->freed || t->ncancel != 0 || t->n >= most || !xfs_writable(fs) ||
           fs->log_cache == NULL;
}

bool xfs_txn_busy(const struct xfs *fs, uint64_t lba, uint32_t count, uint64_t *past) {
    const struct xfs_txn *t = txn_of(fs);
    for (uint32_t i = 0; i < t->nbusy; i++) {
        if (lba < t->busy[i].lba + t->busy[i].count && t->busy[i].lba < lba + count) {
            *past = t->busy[i].lba + t->busy[i].count;
            return true;
        }
    }
    return false;
}

int xfs_txn_log_in_parts(struct xfs *fs, uint32_t wanted) {
    struct xfs_txn *t = txn_of(fs);
    uint64_t kept = 0;
    for (uint32_t i = 0; i < t->nbusy; i++) {
        kept += t->busy[i].count;
    }
    if (t->committing || kept < wanted) {
        return KERR_NOSPC; /* what is kept back could not have held the run: there is no room */
    }
    t->rolled++;
    return commit(fs, t);
}

int xfs_txn_flush(struct xfs *fs) {
    struct xfs_txn *t = txn_of(fs);
    if (t->fs != fs || t->depth != 0 || t->committing) {
        return KERR_OK;
    }
    return commit(fs, t);
}

void xfs_txn_begin(struct xfs *fs) {
    struct xfs_txn *t = txn_of(fs);
    t->fs = fs; /* the record the caller holds now: a mount's may have been copied since */
    if (t->depth++ == 0) {
        xfs_step(XFS_STEP_OPERATION);
    }
}

int xfs_txn_end(struct xfs *fs, int rc) {
    struct xfs_txn *t = txn_of(fs);
    int committed = KERR_OK;
    if (t->depth > 0 && --t->depth == 0) {
        if (logged_now(fs, t)) {
            committed = commit(fs, t);
        } else {
            t->waited++;
        }
        t->freed = false;
        xfs_step(XFS_STEP_NONE);
        committed = committed != KERR_OK ? committed : checkpoint_if_crowded(fs, t);
    }
    return rc != KERR_OK ? rc : committed;
}

bool xfs_txn_open(const struct xfs *fs) {
    return txn_of(fs)->depth != 0;
}

/* Takes a block out of the open transaction, if it is in it. */
static void unjoin(struct xfs *fs, struct xfs_txn *t, uint64_t lba) {
    for (uint32_t i = 0; i < t->n; i++) {
        if (t->joined[i]->lba == lba) {
            t->joined[i]->owed = 0; /* freed: nothing is owed to what it was */
            t->joined[i]->owed_parts = 0;
            t->joined[i]->joined = false;
            bcache_put(fs->cache, t->joined[i]);
            t->joined[i] = t->joined[--t->n];
            return;
        }
    }
}

void xfs_txn_freed(struct xfs *fs, uint64_t fsb, uint32_t count) {
    struct xfs_txn *t = txn_of(fs);
    uint64_t lba = xfs_fsb_to_block(fs, fsb);
    if (t->depth != 0 && t->nbusy < XFS_TXN_BUSY) {
        t->busy[t->nbusy].lba = lba, t->busy[t->nbusy].count = count; /* kept from the allocator until logged */
        t->nbusy++;
    } else if (t->depth != 0) {
        t->freed = true; /* no room to keep it back: the operation is logged at its end */
    }
    for (uint32_t i = 0; i < count; i++) {
        if (t->shadow_of[shadow_slot(lba + i)] == lba + i + 1u) {
            t->shadow_of[shadow_slot(lba + i)] = 0; /* freed: the next thing in it is logged whole */
        }
    }
    if (t->depth == 0 || (t->nlogged == 0 && t->n == 0)) {
        return; /* nothing of these blocks is in the log or about to be */
    }
    for (uint32_t i = 0; i < count; i++) {
        unjoin(fs, t, lba + i);
        if (t->logged[logged_slot(t, lba + i)] == 0) {
            continue;
        }
        if (t->ncancel == XFS_TXN_BLOCKS) {
            (void)commit(fs, t);
            t->rolled++;
        }
        t->cancel[t->ncancel++] = lba + i;
    }
}

void xfs_txn_counts(const struct xfs *fs, uint64_t *outside, uint64_t *rolled) {
    *outside = txn_of(fs)->outside;
    *rolled = txn_of(fs)->rolled + txn_of(fs)->unlogged;
}
