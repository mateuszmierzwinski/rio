/* bcache — a buffer cache over one block device.
 *
 * It exists because the device is at the far end of a network: XFS reads a
 * superblock, then an AG header, then a btree root, then a leaf, and each
 * one of those is a round trip. Blocks are kept, so walking a directory
 * twice costs one walk, and a read-modify-write of part of a block does not
 * have to fetch it again.
 *
 * A buffer handed out by bcache_get is pinned until bcache_put: eviction
 * cannot take it away while a caller is parsing it. Writes mark it dirty and
 * go to the device at bcache_flush, or earlier if the buffer is evicted.
 * There is no ordering guarantee between dirty buffers, with one exception
 * a journal needs: a **write-ahead range** (bcache_set_write_ahead), whose
 * dirty blocks reach the device before any other dirty block does. */
#ifndef MINIKERN_CORE_BCACHE_H
#define MINIKERN_CORE_BCACHE_H

#include <stdbool.h>
#include <stdint.h>

#include "core/blockdev.h"
#include "core/ports.h"

#define BCACHE_MAX_SLOTS 64u

/* One cached block. data is the caller's to read, and to write as long as
 * bcache_dirty is called before the put. */
struct bbuf {
    uint64_t lba;
    uint8_t *data;
    uint32_t refs;
    uint64_t used;  /* bcache's clock when last acquired: the LRU order */
    bool valid;
    bool dirty;
    struct bcache *owner; /* the cache it is a slot of: `bcache_dirty` tells its hook */
    uint32_t checked;     /* bcache_note_checked's: which parts, each `checked_len` long, were found whole */
    uint32_t checked_len; /* 0: none yet */
    uint32_t owed;        /* bcache_owe's: what its holder still has to do to the whole block; 0: nothing */
    /* The same for equal parts of the block (an inode of eight, a header sector of eight): which parts, how
     * long each is, and what each is owed. At most BCACHE_OWED_PARTS of one length at a time. */
    uint8_t owed_parts;
    uint16_t owed_part_len;
    uint16_t owed_part_what[8];
    bool joined;          /* the dirty hook's own mark (a transaction holds the block): the cache only clears it with `owed` */
    uint32_t dirty_next, dirty_prev; /* the cache's list of its dirty slots, as index + 1; 0: the end */
    bool chained;   /* in the index under `lba` (a large cache's; see bcache_init_large) */
    uint32_t chain; /* the next slot of its bucket, as index + 1; 0: the last */
};

/* How many dirty blocks a flush finds with one look at the dirty ones. With
 * a look at every slot for every run, a checkpoint of a few hundred runs in
 * an 8,192-slot cache was millions of slots visited: milliseconds of every
 * `fsync` under a browser (plan K5.7). */
#define BCACHE_DIRTY_BATCH 128u
#define BCACHE_OWED_PARTS 8u

/* **`lock` protects the slot table and the gather buffer** — every slot's
 * `lba`, `valid` and `refs`, the choice of a victim and the fill that
 * follows it, `gather`'s contents from the copy until the device call
 * returns, the write-ahead range and the counters. A device call may let
 * the kernel lock go (a driver waiting for its interrupt), and without this
 * a second thread entering the cache meanwhile picked the slot still being
 * filled, or refilled the gather buffer under a write the device had not
 * yet read: the right block numbers carrying another buffer's bytes.
 *
 * Held by every public operation that walks the slots or reaches the
 * device; not by `bcache_put` and `bcache_dirty`, which touch only the
 * caller's own pinned buffer and never wait. A write clears `dirty`
 * *before* the device call, so a holder that changes a pinned block while
 * it is being written leaves it dirty, and it goes out again. */
struct bcache {
    struct exclusion_port lock; /* bcache_set_lock's; none by default */
    const struct blockdev *dev;
    struct bbuf *slots;                 /* `own`, or a large cache's table */
    struct bbuf own[BCACHE_MAX_SLOTS];
    uint32_t nslots;
    uint32_t *buckets; /* a large cache's index by block number: slot index + 1, 0 for none; NULL: slots are searched */
    uint32_t nbuckets; /* a power of two */
    uint32_t hand;     /* where the search for a victim goes on */
    /* The dirty slots, listed: a flush looks at these and not at every slot.
     * `dirty_head` is index + 1 of the first, 0 for none. */
    uint32_t dirty_head, ndirty;
    /* `bcache_write_where`'s question while it runs: only the blocks it says
     * yes to are written. NULL: every dirty block. */
    bool (*wanted)(void *self, uint64_t lba);
    void *wanted_self;
    /* A flush's worklist: the lowest dirty block numbers of its range, in
     * order, found by one look at the dirty slots (bcache.c, `flush_runs`). */
    uint64_t lowest[BCACHE_DIRTY_BATCH];
    /* Told of every block marked dirty with `bcache_dirty` (`bcache_set_dirty_hook`). */
    void (*on_dirty)(void *self, struct bbuf *b);
    void *on_dirty_self;
    uint8_t *gather;       /* bcache_set_gather's buffer; NULL: one block per write */
    uint32_t gather_slots; /* how many blocks it holds */
    uint64_t clock;
    /* Counters, for the netstat log and for tests that assert a read was
     * served from memory rather than from the network. */
    uint64_t hits;
    uint64_t misses;
    uint64_t writebacks;
    /* bcache_set_write_ahead's range; ahead_count 0: none. */
    uint64_t ahead_lba;
    uint64_t ahead_count;
    bool direct_runs;       /* bcache_set_direct_runs */
    uint64_t direct_blocks; /* blocks moved that way */
};

/* Takes nslots buffers of dev->block_size bytes from mem (which must be at
 * least nslots * block_size and stay alive as long as the cache does).
 * KERR_INVAL on a bad device or slot count. */
int bcache_init(struct bcache *c, const struct blockdev *dev, void *mem, uint32_t nslots);

/* **A cache of more than `BCACHE_MAX_SLOTS` blocks** (2026-12-24). With 64
 * blocks a filesystem's own structures did not stay in memory: a path was
 * walked through directory blocks read from the device again each time, and
 * a `stat` cost 1.3 ms under Firefox. `table` is memory of
 * `bcache_table_bytes(nslots)` for the slots and an index by block number, so
 * that finding a block does not mean looking at every slot; a victim is the
 * least recently used of the next 64 slots, not of all of them. Otherwise as
 * `bcache_init`. KERR_INVAL for a count below 1 or above `BCACHE_LARGE_MAX`. */
#define BCACHE_LARGE_MAX 65536u
uint32_t bcache_table_bytes(uint32_t nslots);
int bcache_init_large(struct bcache *c, const struct blockdev *dev, void *mem, uint32_t nslots, void *table);

/* How many blocks the cache holds now, and its counters: `/proc/blockcache`. */
struct bcache_counts {
    uint32_t slots, valid, dirty;
    uint64_t hits, misses, writebacks;
    uint64_t direct_blocks; /* moved past the cache (bcache_set_direct_runs) */
};
void bcache_counts(const struct bcache *c, struct bcache_counts *out);

/* Gives the cache a buffer of `slots` blocks to write back **runs** with:
 * a flush then writes consecutive dirty blocks with one device call (up to
 * `slots` at a time) instead of one call per block. A card programs a
 * multi-block write once, so this is the difference between 0.4 MB/s and
 * several on the SD card. NULL keeps one block per call. */
void bcache_set_gather(struct bcache *c, void *mem, uint32_t slots);

/* **Whole blocks that are not in the cache go straight to and from the
 * device, several a call**, in `bcache_pread` and `bcache_pwrite`: for a
 * cache whose device pays for each call and whose filesystem moves a file's
 * data through it (FAT on a USB stick, where a 64 MiB file was 16,384 device
 * commands, one evicted block each). They are not kept in the cache; a block
 * that is in it, and the partial ends of a range, go through it as before.
 * It needs a gather buffer, and it is not for a cache with a write-ahead
 * range (it does nothing there): such a write would overtake the journal.
 * Off unless told. */
void bcache_set_direct_runs(struct bcache *c, bool on);

/* Names who is told of every block `bcache_dirty` marks: a filesystem's
 * transactions, which must log a block before it may reach the device. The
 * hook may pin the block (`bcache_pin`); it runs with whatever the caller of
 * `bcache_dirty` holds. `bcache_dirty_untold` marks a block without telling:
 * a file's contents, which no log carries. */
void bcache_set_dirty_hook(struct bcache *c, void (*on_dirty)(void *self, struct bbuf *b), void *self);
void bcache_dirty_untold(struct bbuf *b);

/* One more hold of a block the caller already holds or is being told of:
 * given back with `bcache_put`. A held block is never a victim. */
void bcache_pin(struct bbuf *b);

/* Makes the cache take `lock` around each operation (struct bcache says
 * what it protects). Needed whenever the device below can release the
 * kernel lock while it waits; a cache with none relies on its callers being
 * one at a time. Set before the cache is shared. */
void bcache_set_lock(struct bcache *c, struct exclusion_port lock);

/* **What a holder found whole, remembered until the block is read again.**
 * `at` is `len` bytes inside a cached block's data, at a multiple of `len`
 * (the block itself, or one of at most 32 equal parts: a sector, an inode).
 * A filesystem that checksums a block at every use spent 38% of a remove on
 * blocks that had never left memory (plan K5.6); it asks here first and says
 * so after a check that passed. The note is the slot's: a block read from
 * the device, or claimed zeroed, starts with none. False, and nothing noted,
 * for bytes that are not such a part of this cache. */
bool bcache_was_checked(const struct bcache *c, const uint8_t *at, uint32_t len);
void bcache_note_checked(struct bcache *c, const uint8_t *at, uint32_t len);

/* **Something a holder owes a whole block before it leaves the cache's
 * hands**, noted on the slot: a filesystem's checksum, which it would
 * otherwise recompute after every change (eight times in one allocation;
 * a third of a write's time, plan K5.7) and now computes once, when its
 * transaction ends. True, with `what` (not 0) noted and the block marked
 * checked, when `at` is the whole of a cached block; false, and nothing
 * noted, for anything else: the caller does it now. The holder reads and
 * clears `owed` itself; a block read again or claimed zeroed owes nothing. */
bool bcache_owe(struct bcache *c, const uint8_t *at, uint32_t len, uint32_t what);

/* Whether `len` bytes at `at` (a whole block, or one of its parts) are owed something still: what is there
 * is its holder's to finish, and a checksum read from it now says nothing. */
bool bcache_is_owed(const struct bcache *c, const uint8_t *at, uint32_t len);

/* Every dirty block `wanted` says yes to, written back in block order.
 * **Not behind the write-ahead range, and with no device flush**: its
 * caller has put the journal on the device already, or writes blocks no
 * journal describes (a filesystem's `fsync`: files' contents, without the
 * blocks its log has images of; plan K6.5). So `wanted` must say no to
 * every block that may only follow a journal not yet written. */
int bcache_write_where(struct bcache *c, bool (*wanted)(void *self, uint64_t lba), void *self);

/* **What a power cut does to the cache**: every dirty block forgotten,
 * unwritten, whoever holds it. For a test that cuts the power; nothing that
 * runs may call it. (A test that cleared the slots' flags itself left the
 * list of dirty slots pointing at them: an endless flush, 2026-12-25.) */
void bcache_lose_what_is_dirty(struct bcache *c);

/* The block at lba, read from the device if it is not already here, pinned.
 * KERR_OK and *out set, or KERR_INVAL/KERR_IO/KERR_NOMEM (every slot
 * pinned). Every successful get needs a put. */
int bcache_get(struct bcache *c, uint64_t lba, struct bbuf **out);

/* The block at lba, pinned, as zeroes and dirty: for a block whose old
 * contents nobody may see — one just allocated — so it is not read first. */
int bcache_get_zeroed(struct bcache *c, uint64_t lba, struct bbuf **out);
/* The same without telling the dirty hook: for a file's contents. */
int bcache_get_zeroed_untold(struct bcache *c, uint64_t lba, struct bbuf **out);

/* Releases a pin. A dirty buffer stays dirty and in the cache. */
void bcache_put(struct bcache *c, struct bbuf *b);

/* Says the caller changed b->data, so it must reach the device. */
void bcache_dirty(struct bbuf *b);

/* Writes every dirty buffer, then flushes the device. The write-ahead
 * range goes first, and the device is flushed after it before anything
 * else is written; if it cannot be written, nothing else is. */
int bcache_flush(struct bcache *c);

/* How many bytes of changed blocks wait in the cache for the device. A
 * look without the lock: a count for a report, a block out either way. */
uint64_t bcache_dirty_bytes(const struct bcache *c);

/* Writes the dirty buffers in [lba, lba+count) — only those, in block
 * order — then flushes the device. For a journal: its records must be on
 * the device before the blocks they describe. KERR_INVAL for an empty
 * range or one past the device; the first write error otherwise, with
 * what failed left dirty. */
int bcache_flush_range(struct bcache *c, uint64_t lba, uint64_t count);

/* Names the range whose dirty blocks are written before any other dirty
 * block leaves the cache — at bcache_flush, and when evicting a dirty block
 * outside it — with a device flush between. A journal's log: write-ahead
 * holds even when eviction, not a flush, is what writes a block back.
 * count 0 removes it. */
void bcache_set_write_ahead(struct bcache *c, uint64_t lba, uint64_t count);

/* Forgets every clean, unpinned buffer. For when something else may have
 * changed the device under us; dirty buffers are kept, not discarded. */
void bcache_invalidate(struct bcache *c);

/* Discards count blocks at lba on the device, and forgets any copy of them
 * here, so a later read sees what the device now holds. KERR_NOTSUP when
 * the device cannot discard; KERR_BUSY when one of them is dirty or pinned
 * — a block somebody is writing is not free, and the caller (which flushed
 * first) has made a mistake worth hearing about rather than a write lost. */
int bcache_discard(struct bcache *c, uint64_t lba, uint32_t count);

/* Byte-granular access, for a block device opened as a file: these do the
 * read-modify-write for partial blocks. off and n are bytes, and a transfer
 * that would run past the end of the device is KERR_INVAL. */
int bcache_pread(struct bcache *c, uint64_t off, void *buf, uint32_t n);
int bcache_pwrite(struct bcache *c, uint64_t off, const void *buf, uint32_t n);

#endif
