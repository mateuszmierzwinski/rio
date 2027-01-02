#include "core/bcache.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define BS 512u
#define DEV_BLOCKS 32u
#define SLOTS 4u

/* A RAM-backed block device that counts what the cache asked of it. */
struct ram {
    uint8_t data[DEV_BLOCKS * BS];
    uint32_t reads, writes, flushes, discards;
    uint64_t order[DEV_BLOCKS]; /* the first block of each write, in the order written */
    int fail_read, fail_write;
    struct blockdev dev;
};

static int ram_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    struct ram *r = self;
    r->reads++;
    if (r->fail_read != KERR_OK) {
        return r->fail_read;
    }
    if (!blockdev_in_range(&r->dev, lba, count)) {
        return KERR_INVAL;
    }
    memcpy(buf, r->data + lba * BS, count * BS);
    return KERR_OK;
}

static int ram_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    struct ram *r = self;
    r->writes++;
    if (r->fail_write != KERR_OK) {
        return r->fail_write;
    }
    if (!blockdev_in_range(&r->dev, lba, count) || r->dev.read_only) {
        return KERR_INVAL;
    }
    if (r->writes <= DEV_BLOCKS) {
        r->order[r->writes - 1u] = lba;
    }
    memcpy(r->data + lba * BS, buf, count * BS);
    return KERR_OK;
}

static int ram_flush(void *self) {
    ((struct ram *)self)->flushes++;
    return KERR_OK;
}

/* Discarded blocks read back as 0xee: anything but what was there. */
static int ram_discard(void *self, uint64_t lba, uint32_t count) {
    struct ram *r = self;
    r->discards++;
    memset(r->data + lba * BS, 0xee, count * BS);
    return KERR_OK;
}

static struct ram ram;
static struct bcache cache;
static uint8_t cache_mem[SLOTS * BS];

static void setup(bool read_only) {
    memset(&ram, 0, sizeof ram);
    ram.dev = (struct blockdev){.read = ram_read,
                                .write = ram_write,
                                .flush = ram_flush,
                                .discard = ram_discard,
                                .self = &ram,
                                .block_size = BS,
                                .blocks = DEV_BLOCKS,
                                .read_only = read_only};
    for (uint32_t i = 0; i < DEV_BLOCKS; i++) {
        memset(ram.data + i * BS, (int)i, BS);  /* block n is full of n */
    }
    KTEST_CHECK(bcache_init(&cache, &ram.dev, cache_mem, SLOTS) == KERR_OK);
}

static void test_init_checks_its_arguments(void) {
    struct blockdev bad;
    setup(false);
    bad = ram.dev;
    bad.block_size = 500u;  /* not a power of two, and under 512 */
    KTEST_CHECK(bcache_init(&cache, &bad, cache_mem, SLOTS) == KERR_INVAL);
    bad.block_size = 1024u;  /* fine, but the slots are not */
    KTEST_CHECK(bcache_init(&cache, &bad, cache_mem, 0) == KERR_INVAL);
    KTEST_CHECK(bcache_init(&cache, &bad, cache_mem, BCACHE_MAX_SLOTS + 1u) == KERR_INVAL);
    KTEST_CHECK(bcache_init(&cache, NULL, cache_mem, SLOTS) == KERR_INVAL);
    KTEST_CHECK(bcache_init(&cache, &ram.dev, NULL, SLOTS) == KERR_INVAL);
}

/* The point of the cache: the second read of a block costs no round trip. */
static void test_a_second_read_is_free(void) {
    struct bbuf *a, *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 3, &a) == KERR_OK);
    KTEST_CHECK(a->data[0] == 3 && a->lba == 3);
    bcache_put(&cache, a);
    KTEST_CHECK(bcache_get(&cache, 3, &b) == KERR_OK);
    bcache_put(&cache, b);
    KTEST_CHECK(ram.reads == 1 && cache.hits == 1 && cache.misses == 1);
}

static void test_out_of_range_is_refused(void) {
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, DEV_BLOCKS, &b) == KERR_INVAL);
    KTEST_CHECK(bcache_get(&cache, DEV_BLOCKS + 100u, &b) == KERR_INVAL);
    KTEST_CHECK(ram.reads == 0);
}

/* A pinned buffer cannot be evicted; when every slot is pinned the cache
 * says so rather than quietly stealing one out from under a caller. */
static void test_pins_are_honoured(void) {
    struct bbuf *held[SLOTS];
    struct bbuf *extra;
    setup(false);
    for (uint32_t i = 0; i < SLOTS; i++) {
        KTEST_CHECK(bcache_get(&cache, i, &held[i]) == KERR_OK);
    }
    KTEST_CHECK(bcache_get(&cache, SLOTS, &extra) == KERR_NOMEM);
    bcache_put(&cache, held[0]);
    KTEST_CHECK(bcache_get(&cache, SLOTS, &extra) == KERR_OK);
    KTEST_CHECK(extra->data[0] == SLOTS);
    /* The ones still pinned kept their contents. */
    for (uint32_t i = 1; i < SLOTS; i++) {
        KTEST_CHECK(held[i]->data[0] == i && held[i]->lba == i);
    }
}

static void test_eviction_writes_dirty_blocks_back(void) {
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 0, &b) == KERR_OK);
    b->data[7] = 0xaa;
    bcache_dirty(b);
    bcache_put(&cache, b);
    /* Fill the cache past its size, so block 0's slot is reused. */
    for (uint32_t i = 1; i <= SLOTS; i++) {
        KTEST_CHECK(bcache_get(&cache, i, &b) == KERR_OK);
        bcache_put(&cache, b);
    }
    KTEST_CHECK(cache.writebacks == 1 && ram.writes == 1);
    KTEST_CHECK(ram.data[7] == 0xaa);
}

/* What a holder found whole is remembered for the parts it said, until the
 * block is read from the device again or claimed zeroed. */
static void test_a_check_is_remembered_until_the_block_is_read_again(void) {
    struct bbuf *b, *other;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 3, &b) == KERR_OK);
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, BS));
    bcache_note_checked(&cache, b->data, BS);
    KTEST_CHECK(bcache_was_checked(&cache, b->data, BS));
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, BS / 2u)); /* another size is another question */
    bcache_note_checked(&cache, b->data + BS / 4u, BS / 4u);
    KTEST_CHECK(bcache_was_checked(&cache, b->data + BS / 4u, BS / 4u));
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, BS / 4u) && !bcache_was_checked(&cache, b->data, BS));
    bcache_put(&cache, b);
    for (uint32_t i = 8; i < 8u + SLOTS; i++) { /* pushed out by others */
        KTEST_CHECK(bcache_get(&cache, i, &other) == KERR_OK);
        bcache_put(&cache, other);
    }
    KTEST_CHECK(bcache_get(&cache, 3, &b) == KERR_OK);
    KTEST_CHECK(!bcache_was_checked(&cache, b->data + BS / 4u, BS / 4u));
    bcache_note_checked(&cache, b->data, BS);
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_get_zeroed(&cache, 3, &b) == KERR_OK);
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, BS));
    bcache_put(&cache, b);
}

/* What a holder owes a whole block is noted on its slot and vouches for it;
 * other bytes or nothing owed are refused, and so is a part smaller than an
 * eighth of the block or one of another length than the parts owed already;
 * a block read again or claimed zeroed owes nothing. */
static void test_what_is_owed_a_whole_block(void) {
    static uint8_t elsewhere[BS];
    struct bbuf *b, *other;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 2, &b) == KERR_OK);
    KTEST_CHECK(b->owed == 0 && !bcache_owe(&cache, b->data, BS / 16u, 5u) && !bcache_owe(&cache, elsewhere, BS, 5u));
    KTEST_CHECK(!bcache_owe(&cache, b->data + BS / 8u, BS / 8u, 7u) && b->owed_parts == 0); /* nobody holds the block */
    b->joined = true;
    KTEST_CHECK(!bcache_is_owed(&cache, b->data + BS / 8u, BS / 8u) && bcache_owe(&cache, b->data + BS / 8u, BS / 8u, 7u));
    KTEST_CHECK(b->owed_parts == 2u && b->owed_part_what[1] == 7u && bcache_is_owed(&cache, b->data + BS / 8u, BS / 8u) &&
                bcache_was_checked(&cache, b->data + BS / 8u, BS / 8u) && !bcache_is_owed(&cache, b->data, BS / 8u));
    KTEST_CHECK(!bcache_owe(&cache, b->data, BS / 4u, 5u) && b->owed_parts == 2u); /* another length while parts are owed */
    b->owed_parts = 0;
    b->joined = false;
    KTEST_CHECK(!bcache_owe(&cache, b->data, BS, 0) && b->owed == 0 && !bcache_was_checked(&cache, b->data, BS));
    KTEST_CHECK(bcache_owe(&cache, b->data, BS, 5u) && b->owed == 5u && bcache_was_checked(&cache, b->data, BS));
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_get_zeroed(&cache, 2, &b) == KERR_OK && b->owed == 0);
    KTEST_CHECK(bcache_owe(&cache, b->data, BS, 9u));
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    for (uint32_t i = 8; i < 8u + SLOTS; i++) { /* pushed out by others */
        KTEST_CHECK(bcache_get(&cache, i, &other) == KERR_OK);
        bcache_put(&cache, other);
    }
    KTEST_CHECK(bcache_get(&cache, 2, &b) == KERR_OK && b->owed == 0);
    bcache_put(&cache, b);
}

/* The list of dirty slots follows every way a block becomes dirty or clean:
 * marked, written back by a flush or an eviction, a write that fails. */
static void test_the_dirty_list_follows_every_change(void) {
    struct bbuf *b, *other;
    setup(false);
    KTEST_CHECK(cache.ndirty == 0 && cache.dirty_head == 0);
    for (uint64_t lba = 0; lba < 3u; lba++) {
        KTEST_CHECK(bcache_get(&cache, lba, &b) == KERR_OK);
        bcache_dirty(b);
        bcache_dirty(b); /* twice is once */
        bcache_put(&cache, b);
    }
    KTEST_CHECK(cache.ndirty == 3u && bcache_dirty_bytes(&cache) == 3u * BS);
    KTEST_CHECK(bcache_flush_range(&cache, 1, 1) == KERR_OK);
    KTEST_CHECK(cache.ndirty == 2u && bcache_dirty_bytes(&cache) == 2u * BS);
    for (uint32_t i = 8; i < 8u + SLOTS; i++) { /* evictions write the other two */
        KTEST_CHECK(bcache_get(&cache, i, &other) == KERR_OK);
        bcache_put(&cache, other);
    }
    KTEST_CHECK(cache.ndirty == 0 && cache.dirty_head == 0 && ram.writes == 3u);
    KTEST_CHECK(bcache_get(&cache, 5, &b) == KERR_OK);
    bcache_dirty(b);
    bcache_put(&cache, b);
    ram.fail_write = KERR_IO;
    KTEST_CHECK(bcache_flush(&cache) == KERR_IO && cache.ndirty == 1u); /* still owed to the device */
    ram.fail_write = KERR_OK;
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK && cache.ndirty == 0 && cache.dirty_head == 0);
    for (uint64_t lba = 0; lba < 3u; lba++) { /* and a power cut: forgotten, never written */
        KTEST_CHECK(bcache_get(&cache, lba, &b) == KERR_OK);
        b->data[0] = 0xee;
        bcache_dirty(b);
        bcache_put(&cache, b);
    }
    ram.writes = 0;
    bcache_lose_what_is_dirty(&cache);
    KTEST_CHECK(cache.ndirty == 0 && cache.dirty_head == 0 && bcache_flush(&cache) == KERR_OK && ram.writes == 0);
    KTEST_CHECK(bcache_get(&cache, 1, &b) == KERR_OK && b->data[0] == 1); /* the device's, read again */
    bcache_put(&cache, b);
}

static bool odd_blocks(void *self, uint64_t lba) {
    (void)self;
    return (lba & 1u) != 0;
}

/* A write of only the blocks a question says yes to: those reach the device,
 * the others stay dirty for a later flush, and the device is not flushed. */
static void test_a_write_of_only_the_blocks_wanted(void) {
    struct bbuf *b;
    setup(false);
    for (uint64_t lba = 0; lba < 4u; lba++) {
        KTEST_CHECK(bcache_get(&cache, lba, &b) == KERR_OK);
        b->data[0] = 0x50;
        bcache_dirty(b);
        bcache_put(&cache, b);
    }
    KTEST_CHECK(bcache_write_where(&cache, odd_blocks, NULL) == KERR_OK);
    KTEST_CHECK(ram.writes == 2u && ram.flushes == 0 && cache.ndirty == 2u);
    KTEST_CHECK(ram.data[0] == 0 && ram.data[1 * BS] == 0x50 && ram.data[2 * BS] == 2 && ram.data[3 * BS] == 0x50);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK && ram.writes == 4u && cache.ndirty == 0);
    KTEST_CHECK(ram.data[0] == 0x50 && ram.data[2 * BS] == 0x50);
}

/* Bytes that are no part of a cached block are never "checked", and noting
 * them changes nothing. */
static void test_a_check_of_other_bytes_is_not_remembered(void) {
    static uint8_t elsewhere[BS];
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 1, &b) == KERR_OK);
    bcache_note_checked(&cache, elsewhere, BS);
    bcache_note_checked(&cache, b->data + 1, BS / 2u); /* not at a multiple of its length */
    bcache_note_checked(&cache, b->data, 8u);           /* more than 32 parts */
    bcache_note_checked(&cache, b->data + BS / 2u, BS); /* over the block's end */
    bcache_note_checked(NULL, b->data, BS);
    KTEST_CHECK(!bcache_was_checked(&cache, elsewhere, BS) && !bcache_was_checked(&cache, b->data + 1, BS / 2u));
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, 8u) && !bcache_was_checked(&cache, b->data + BS / 2u, BS));
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, BS) && !bcache_was_checked(NULL, b->data, BS));
    KTEST_CHECK(!bcache_was_checked(&cache, b->data, 0));
    bcache_put(&cache, b);
}

static void test_the_least_recently_used_goes_first(void) {
    struct bbuf *b;
    setup(false);
    for (uint32_t i = 0; i < SLOTS; i++) {
        KTEST_CHECK(bcache_get(&cache, i, &b) == KERR_OK);
        bcache_put(&cache, b);
    }
    KTEST_CHECK(bcache_get(&cache, 0, &b) == KERR_OK);  /* 0 is now the newest */
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_get(&cache, SLOTS, &b) == KERR_OK);  /* evicts 1, not 0 */
    bcache_put(&cache, b);
    ram.reads = 0;
    KTEST_CHECK(bcache_get(&cache, 0, &b) == KERR_OK);
    bcache_put(&cache, b);
    KTEST_CHECK(ram.reads == 0);  /* still cached */
    KTEST_CHECK(bcache_get(&cache, 1, &b) == KERR_OK);
    bcache_put(&cache, b);
    KTEST_CHECK(ram.reads == 1);  /* was evicted */
}

static void test_flush_writes_everything_once(void) {
    struct bbuf *b;
    setup(false);
    for (uint32_t i = 0; i < 3; i++) {
        KTEST_CHECK(bcache_get(&cache, i, &b) == KERR_OK);
        b->data[0] = 0x5a;
        bcache_dirty(b);
        bcache_put(&cache, b);
    }
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.writes == 3 && ram.flushes == 1);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.writes == 3);  /* nothing is dirty any more */
    KTEST_CHECK(ram.data[0] == 0x5a && ram.data[BS] == 0x5a && ram.data[2 * BS] == 0x5a);
}

static void test_a_failed_read_leaves_nothing_behind(void) {
    struct bbuf *b;
    setup(false);
    ram.fail_read = KERR_IO;
    KTEST_CHECK(bcache_get(&cache, 5, &b) == KERR_IO);
    ram.fail_read = KERR_OK;
    KTEST_CHECK(bcache_get(&cache, 5, &b) == KERR_OK);
    KTEST_CHECK(b->data[0] == 5);  /* not the failed read's leftovers */
    bcache_put(&cache, b);
}

/* A write-back that fails must be reported, not swallowed by the flush. */
static void test_a_failed_write_is_reported(void) {
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 1, &b) == KERR_OK);
    bcache_dirty(b);
    bcache_put(&cache, b);
    ram.fail_write = KERR_IO;
    KTEST_CHECK(bcache_flush(&cache) == KERR_IO);
}

static void test_byte_access_spans_blocks(void) {
    uint8_t buf[BS * 2 + 8];
    setup(false);
    /* Straddling three blocks: the last 4 bytes of block 0, all of block 1,
     * and the head of block 2. */
    KTEST_CHECK(bcache_pread(&cache, BS - 4u, buf, sizeof buf) == KERR_OK);
    KTEST_CHECK(buf[0] == 0 && buf[3] == 0);
    KTEST_CHECK(buf[4] == 1 && buf[4 + BS - 1u] == 1);
    KTEST_CHECK(buf[4 + BS] == 2);
    memset(buf, 0xc3, sizeof buf);
    KTEST_CHECK(bcache_pwrite(&cache, BS - 4u, buf, sizeof buf) == KERR_OK);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.data[BS - 5u] == 0);        /* just before: untouched */
    KTEST_CHECK(ram.data[BS - 4u] == 0xc3);
    KTEST_CHECK(ram.data[BS - 4u + sizeof buf - 1u] == 0xc3);
    KTEST_CHECK(ram.data[BS - 4u + sizeof buf] == 3);  /* just after: untouched */
}

/* Writing whole blocks reads none of them; a partial one still reads its
 * block, and keeps the bytes the write did not cover. */
static void test_a_whole_block_write_reads_nothing(void) {
    uint8_t buf[BS * 2];
    setup(false);
    memset(buf, 0x5a, sizeof buf);
    KTEST_CHECK(bcache_pwrite(&cache, BS * 4u, buf, sizeof buf) == KERR_OK);
    KTEST_CHECK(ram.reads == 0);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.data[BS * 4u] == 0x5a && ram.data[BS * 6u - 1u] == 0x5a);
    KTEST_CHECK(bcache_pwrite(&cache, BS * 7u + 10u, buf, 4u) == KERR_OK);
    KTEST_CHECK(ram.reads == 1);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.data[BS * 7u + 9u] == 7 && ram.data[BS * 7u + 10u] == 0x5a && ram.data[BS * 7u + 14u] == 7);
}

static void test_byte_access_checks_the_end(void) {
    uint8_t buf[16];
    uint64_t bytes = (uint64_t)DEV_BLOCKS * BS;
    setup(false);
    KTEST_CHECK(bcache_pread(&cache, bytes - 8u, buf, 8u) == KERR_OK);
    KTEST_CHECK(bcache_pread(&cache, bytes - 8u, buf, 9u) == KERR_INVAL);
    KTEST_CHECK(bcache_pread(&cache, bytes, buf, 1u) == KERR_INVAL);
    KTEST_CHECK(bcache_pwrite(&cache, bytes - 1u, buf, 2u) == KERR_INVAL);
    KTEST_CHECK(bcache_pread(&cache, 0, buf, 0) == KERR_OK);  /* nothing is nothing */
}

static void test_a_read_only_device_refuses_writes(void) {
    uint8_t buf[8] = {0};
    setup(true);
    KTEST_CHECK(bcache_pwrite(&cache, 0, buf, sizeof buf) == KERR_ROFS);
    KTEST_CHECK(ram.writes == 0);
}

static void test_invalidate_keeps_what_is_not_safe_to_drop(void) {
    struct bbuf *clean, *dirty, *pinned;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 0, &clean) == KERR_OK);
    bcache_put(&cache, clean);
    KTEST_CHECK(bcache_get(&cache, 1, &dirty) == KERR_OK);
    bcache_dirty(dirty);
    bcache_put(&cache, dirty);
    KTEST_CHECK(bcache_get(&cache, 2, &pinned) == KERR_OK);
    bcache_invalidate(&cache);
    KTEST_CHECK(!clean->valid);
    KTEST_CHECK(dirty->valid && dirty->dirty);
    KTEST_CHECK(pinned->valid);
    bcache_put(&cache, pinned);
}

/* A discard reaches the device and the cached copy goes, so the next read
 * sees what the device now holds rather than what it used to. */
static void test_discard_forgets_the_cached_copy(void) {
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 3, &b) == KERR_OK && b->data[0] == 3u);
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_discard(&cache, 2, 3) == KERR_OK);
    KTEST_CHECK(ram.discards == 1u);
    KTEST_CHECK(bcache_get(&cache, 3, &b) == KERR_OK && b->data[0] == 0xeeu);
    bcache_put(&cache, b);
}

/* A dirty or pinned block is somebody's, not free: refused, and the device
 * is not asked. */
static void test_discard_refuses_a_block_in_use(void) {
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get(&cache, 5, &b) == KERR_OK);
    KTEST_CHECK(bcache_discard(&cache, 4, 2) == KERR_BUSY);
    bcache_dirty(b);
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_discard(&cache, 5, 1) == KERR_BUSY);
    KTEST_CHECK(ram.discards == 0);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(bcache_discard(&cache, 5, 1) == KERR_OK);
}

static void test_discard_needs_a_device_that_can(void) {
    setup(false);
    ram.dev.discard = NULL;
    KTEST_CHECK(bcache_discard(&cache, 0, 1) == KERR_NOTSUP);
    setup(true);
    KTEST_CHECK(bcache_discard(&cache, 0, 1) == KERR_NOTSUP);
    setup(false);
    KTEST_CHECK(bcache_discard(&cache, DEV_BLOCKS - 1u, 2) == KERR_INVAL);
    KTEST_CHECK(ram.discards == 0);
}

/* A zeroed get is zeroes and dirty, and never reads the old block. */
static void test_a_zeroed_get_does_not_read(void) {
    struct bbuf *b;
    setup(false);
    KTEST_CHECK(bcache_get_zeroed(&cache, 7, &b) == KERR_OK);
    KTEST_CHECK(ram.reads == 0 && b->dirty && b->data[0] == 0 && b->data[BS - 1u] == 0);
    bcache_put(&cache, b);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK && ram.data[7u * BS] == 0);
}

/* Dirties blocks `lbas` (each filled with its own value + 100). */
static void dirty_blocks(const uint64_t *lbas, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        struct bbuf *b = NULL;
        KTEST_CHECK(bcache_get(&cache, lbas[i], &b) == KERR_OK);
        memset(b->data, (int)(lbas[i] + 100u), BS);
        bcache_dirty(b);
        bcache_put(&cache, b);
    }
}

static uint8_t gather_mem[SLOTS * BS];

/* A run of consecutive dirty blocks goes out in one write; a block apart
 * in another; and the bytes are each block's own. */
static void test_a_flush_writes_runs_together(void) {
    const uint64_t lbas[] = {7, 5, 6, 12};
    setup(false);
    bcache_set_gather(&cache, gather_mem, SLOTS);
    dirty_blocks(lbas, 4);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.writes == 2u); /* 5..7, then 12 */
    for (uint32_t i = 0; i < 4; i++) {
        KTEST_CHECK(ram.data[lbas[i] * BS] == (uint8_t)(lbas[i] + 100u));
        KTEST_CHECK(ram.data[lbas[i] * BS + BS - 1u] == (uint8_t)(lbas[i] + 100u));
    }
    KTEST_CHECK(ram.data[8 * BS] == 8u); /* untouched between the runs */
    KTEST_CHECK(cache.writebacks == 4u);
}

/* Told to, a range of whole blocks nobody has cached is one device call each
 * way and takes no slot; a block that is cached, and a partial end, still go
 * through the cache, and what is read is what was written either way. */
static void test_whole_blocks_go_straight_when_told(void) {
    static uint8_t out[3 * BS + 10], in[3 * BS + 10];
    struct bbuf *b = NULL;
    setup(false);
    bcache_set_gather(&cache, gather_mem, SLOTS);
    bcache_set_direct_runs(&cache, true);
    for (uint32_t i = 0; i < sizeof out; i++) {
        out[i] = (uint8_t)(i * 7u + 3u);
    }
    KTEST_CHECK(bcache_pwrite(&cache, 8 * BS, out, 3 * BS) == KERR_OK);
    KTEST_CHECK(ram.writes == 1u && ram.reads == 0u && cache.misses == 0u); /* one call, nothing cached */
    KTEST_CHECK(memcmp(ram.data + 8 * BS, out, 3 * BS) == 0);
    KTEST_CHECK(bcache_pread(&cache, 8 * BS, in, 3 * BS) == KERR_OK);
    KTEST_CHECK(ram.reads == 1u && memcmp(in, out, 3 * BS) == 0);
    KTEST_CHECK(bcache_get(&cache, 21, &b) == KERR_OK); /* the middle one of 20..22 is cached now */
    bcache_put(&cache, b);
    ram.writes = 0;
    KTEST_CHECK(bcache_pwrite(&cache, 20 * BS, out, 3 * BS + 10) == KERR_OK);
    KTEST_CHECK(ram.writes == 2u); /* 20 and 22 each straight; 21 (cached) and the partial 23 through the cache */
    KTEST_CHECK(bcache_pread(&cache, 20 * BS, in, 3 * BS + 10) == KERR_OK && memcmp(in, out, 3 * BS + 10) == 0);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK && memcmp(ram.data + 20 * BS, out, 3 * BS + 10) == 0);
}

/* Not told, or with a write-ahead range to keep ahead of, nothing goes straight. */
static void test_whole_blocks_go_through_the_cache_otherwise(void) {
    static uint8_t out[2 * BS];
    setup(false);
    bcache_set_gather(&cache, gather_mem, SLOTS);
    KTEST_CHECK(bcache_pwrite(&cache, 8 * BS, out, 2 * BS) == KERR_OK && ram.writes == 0u);
    bcache_set_direct_runs(&cache, true);
    bcache_set_write_ahead(&cache, 0, 4);
    KTEST_CHECK(bcache_pwrite(&cache, 12 * BS, out, 2 * BS) == KERR_OK && ram.writes == 0u);
    KTEST_CHECK(cache.direct_blocks == 0u);
}

/* No gather buffer: one write per block, as before. */
static void test_without_a_gather_buffer_one_write_per_block(void) {
    const uint64_t lbas[] = {5, 6, 7};
    setup(false);
    dirty_blocks(lbas, 3);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.writes == 3u);
}

/* A run that fails is not dropped: its blocks stay dirty, the error is
 * returned, and a later flush writes them. */
static void test_a_failed_run_stays_dirty(void) {
    const uint64_t lbas[] = {2, 3};
    setup(false);
    bcache_set_gather(&cache, gather_mem, SLOTS);
    dirty_blocks(lbas, 2);
    ram.fail_write = KERR_IO;
    KTEST_CHECK(bcache_flush(&cache) == KERR_IO);
    KTEST_CHECK(ram.data[2 * BS] == 2u && ram.data[3 * BS] == 3u);
    ram.fail_write = KERR_OK;
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.data[2 * BS] == 102u && ram.data[3 * BS] == 103u);
}

/* A range flush writes the dirty blocks inside it and no others, then
 * flushes the device; what is outside stays dirty for the next flush. */
static void test_a_range_flush_writes_only_its_blocks(void) {
    const uint64_t lbas[] = {3, 5, 6, 9};
    setup(false);
    dirty_blocks(lbas, 4);
    KTEST_CHECK(bcache_flush_range(&cache, 4, 3) == KERR_OK); /* 4..6 */
    KTEST_CHECK(ram.writes == 2u && ram.flushes == 1u);
    KTEST_CHECK(ram.data[5 * BS] == 105u && ram.data[6 * BS] == 106u);
    KTEST_CHECK(ram.data[3 * BS] == 3u && ram.data[9 * BS] == 9u);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.writes == 4u && ram.data[3 * BS] == 103u && ram.data[9 * BS] == 109u);
}

/* An empty range, or one past the device, is refused before anything is
 * written; a failed write is reported and stays dirty. */
static void test_a_range_flush_refuses_and_keeps_failures(void) {
    const uint64_t lbas[] = {2};
    setup(false);
    dirty_blocks(lbas, 1);
    KTEST_CHECK(bcache_flush_range(&cache, 2, 0) == KERR_INVAL);
    KTEST_CHECK(bcache_flush_range(&cache, DEV_BLOCKS - 1u, 2) == KERR_INVAL);
    KTEST_CHECK(ram.writes == 0 && ram.flushes == 0);
    ram.fail_write = KERR_IO;
    KTEST_CHECK(bcache_flush_range(&cache, 0, 4) == KERR_IO && ram.flushes == 0);
    ram.fail_write = KERR_OK;
    KTEST_CHECK(bcache_flush_range(&cache, 0, 4) == KERR_OK && ram.data[2 * BS] == 102u);
}

#define AHEAD_LBA 20u
#define AHEAD_COUNT 4u

/* A flush writes the write-ahead range first, with a device flush between
 * it and the rest, though its blocks are higher; without the range, block
 * order — the control. */
static void test_the_write_ahead_range_goes_first_at_a_flush(void) {
    const uint64_t lbas[] = {2, AHEAD_LBA + 1u};
    setup(false);
    bcache_set_write_ahead(&cache, AHEAD_LBA, AHEAD_COUNT);
    dirty_blocks(lbas, 2);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.writes == 2u && ram.order[0] == AHEAD_LBA + 1u && ram.order[1] == 2u);
    KTEST_CHECK(ram.flushes == 2u);
    setup(false);
    dirty_blocks(lbas, 2);
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.order[0] == 2u && ram.order[1] == AHEAD_LBA + 1u && ram.flushes == 1u);
}

/* Evicting a dirty block outside the range writes the range's dirty blocks
 * first: block 1 is the oldest and goes when a fifth block is wanted. */
static void test_the_write_ahead_range_goes_first_at_eviction(void) {
    const uint64_t lbas[] = {1, AHEAD_LBA, 2, 3};
    struct bbuf *b;
    setup(false);
    bcache_set_write_ahead(&cache, AHEAD_LBA, AHEAD_COUNT);
    dirty_blocks(lbas, 4);
    KTEST_CHECK(bcache_get(&cache, 4, &b) == KERR_OK);
    bcache_put(&cache, b);
    KTEST_CHECK(ram.writes == 2u && ram.order[0] == AHEAD_LBA && ram.order[1] == 1u);
    KTEST_CHECK(ram.data[AHEAD_LBA * BS] == (uint8_t)(AHEAD_LBA + 100u));
}

/* A range that cannot be written holds everything else back: block 2 is
 * not written while block 21 fails, and is once it can be. */
static void test_a_failed_write_ahead_holds_the_rest_back(void) {
    const uint64_t lbas[] = {2, AHEAD_LBA + 1u};
    setup(false);
    bcache_set_write_ahead(&cache, AHEAD_LBA, AHEAD_COUNT);
    dirty_blocks(lbas, 2);
    ram.fail_write = KERR_IO;
    KTEST_CHECK(bcache_flush(&cache) == KERR_IO);
    KTEST_CHECK(ram.writes == 1u && ram.flushes == 0);
    ram.fail_write = KERR_OK;
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(ram.data[2 * BS] == 102u && ram.data[(AHEAD_LBA + 1u) * BS] == 121u);
}

/* ── a large cache: found through an index, a victim from a window ───── */

#define BIG_SLOTS 256u
#define BIG_BLOCKS 2048u

static uint8_t big_disk[BIG_BLOCKS * BS];
static uint32_t big_reads, big_writes, big_backwards;
static uint64_t big_last; /* the block the last write started at */

static int big_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    big_reads++;
    memcpy(buf, big_disk + lba * BS, (size_t)count * BS);
    return KERR_OK;
}

static int big_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    big_backwards += big_writes != 0 && lba <= big_last ? 1u : 0u;
    big_last = lba;
    big_writes++;
    memcpy(big_disk + lba * BS, buf, (size_t)count * BS);
    return KERR_OK;
}

static int big_flush(void *self) {
    (void)self;
    return KERR_OK;
}

static int big_discard(void *self, uint64_t lba, uint32_t count) {
    (void)self;
    memset(big_disk + lba * BS, 0, (size_t)count * BS);
    return KERR_OK;
}

static const struct blockdev big_dev = {.block_size = BS, .blocks = BIG_BLOCKS, .read = big_read,
                                        .write = big_write, .flush = big_flush, .discard = big_discard};
static struct bcache big;
static uint8_t big_mem[BIG_SLOTS * BS];
static uint8_t big_table[BIG_SLOTS * sizeof(struct bbuf) + 512u * sizeof(uint32_t)];
static uint8_t big_truth[BIG_BLOCKS]; /* what each block's first byte should be */

static void big_setup(void) {
    memset(big_disk, 0, sizeof big_disk);
    memset(big_truth, 0, sizeof big_truth);
    big_reads = big_writes = big_backwards = 0;
    KTEST_CHECK(bcache_table_bytes(BIG_SLOTS) == sizeof big_table);
    KTEST_CHECK(bcache_init_large(&big, &big_dev, big_mem, BIG_SLOTS, big_table) == KERR_OK);
}

static uint8_t big_byte(uint64_t lba) {
    struct bbuf *b = NULL;
    uint8_t v;
    KTEST_CHECK(bcache_get(&big, lba, &b) == KERR_OK);
    v = b->data[0];
    bcache_put(&big, b);
    return v;
}

static void big_set(uint64_t lba, uint8_t v) {
    struct bbuf *b = NULL;
    KTEST_CHECK(bcache_get(&big, lba, &b) == KERR_OK);
    b->data[0] = v;
    bcache_dirty(b);
    bcache_put(&big, b);
    big_truth[lba] = v;
}

static void test_a_large_cache_refuses_what_it_cannot_be(void) {
    KTEST_CHECK(bcache_init_large(&big, &big_dev, big_mem, 0, big_table) == KERR_INVAL);
    KTEST_CHECK(bcache_init_large(&big, &big_dev, big_mem, BCACHE_LARGE_MAX + 1u, big_table) == KERR_INVAL);
    KTEST_CHECK(bcache_init_large(&big, &big_dev, big_mem, BIG_SLOTS, NULL) == KERR_INVAL);
    KTEST_CHECK(bcache_init_large(&big, &big_dev, NULL, BIG_SLOTS, big_table) == KERR_INVAL);
}

/* As many blocks as it has slots stay in memory: read once, never again. */
static void test_a_large_cache_keeps_as_many_blocks_as_it_has_slots(void) {
    big_setup();
    for (uint64_t lba = 0; lba < BIG_SLOTS; lba++) {
        (void)big_byte(lba * 7u % BIG_BLOCKS);
    }
    KTEST_CHECK(big_reads == BIG_SLOTS);
    for (uint64_t lba = 0; lba < BIG_SLOTS; lba++) {
        (void)big_byte(lba * 7u % BIG_BLOCKS);
    }
    KTEST_CHECK(big_reads == BIG_SLOTS && big.hits == BIG_SLOTS);
}

/* A block that lost its slot is read again, and the block that took the slot
 * is found: the index follows a slot from one block to the next. */
static void test_a_reused_slot_is_found_under_its_new_block_only(void) {
    big_setup();
    for (uint64_t lba = 0; lba < BIG_BLOCKS; lba++) {
        big_set(lba, (uint8_t)(lba % 251u + 1u));
    }
    for (uint64_t lba = 0; lba < BIG_BLOCKS; lba++) {
        KTEST_CHECK(big_byte(lba) == big_truth[lba]);
    }
    KTEST_CHECK(bcache_flush(&big) == KERR_OK);
    for (uint64_t lba = 0; lba < BIG_BLOCKS; lba++) {
        KTEST_CHECK(big_disk[lba * BS] == big_truth[lba]);
    }
}

/* A block used again and again is not the one that goes, though the victim
 * is only the oldest of a window. */
static void test_a_block_in_use_survives_the_others(void) {
    big_setup();
    (void)big_byte(5);
    for (uint64_t lba = 100; lba < 100u + 4u * BIG_SLOTS; lba++) {
        (void)big_byte(lba);
        (void)big_byte(5);
    }
    big_reads = 0;
    (void)big_byte(5);
    KTEST_CHECK(big_reads == 0);
}

/* More dirty blocks than a flush finds with one look (BCACHE_DIRTY_BATCH):
 * every one written, lowest first, each once, and a range's flush writes
 * only its own. */
static void test_a_flush_of_more_dirty_blocks_than_one_look_finds(void) {
    uint32_t in_range = 0;
    big_setup();
    for (uint32_t i = 0; i < 200u; i++) {
        big_set((uint64_t)i * 7u % BIG_BLOCKS, (uint8_t)(i % 250u + 1u)); /* 0, 7, .. 1393: apart */
    }
    for (uint64_t lba = 1500; lba < 1510u; lba++) {
        big_set(lba, 9); /* one run */
    }
    KTEST_CHECK(bcache_dirty_bytes(&big) == 210u * BS);
    KTEST_CHECK(bcache_flush_range(&big, 0, 700) == KERR_OK);
    for (uint64_t lba = 0; lba < BIG_BLOCKS; lba++) {
        in_range += lba < 700u && big_truth[lba] != 0 ? 1u : 0u;
        KTEST_CHECK(big_disk[lba * BS] == (lba < 700u ? big_truth[lba] : 0));
    }
    KTEST_CHECK(big_writes == in_range && in_range == 100u && big_backwards == 0);
    KTEST_CHECK(bcache_flush(&big) == KERR_OK);
    for (uint64_t lba = 0; lba < BIG_BLOCKS; lba++) {
        KTEST_CHECK(big_disk[lba * BS] == big_truth[lba]);
    }
    KTEST_CHECK(big_writes == 210u && big_backwards == 0 && bcache_dirty_bytes(&big) == 0);
    KTEST_CHECK(bcache_flush(&big) == KERR_OK && big_writes == 210u); /* nothing left to write */
}

static void test_a_discarded_or_invalidated_block_is_read_again(void) {
    big_setup();
    big_set(9, 77);
    KTEST_CHECK(bcache_flush(&big) == KERR_OK);
    KTEST_CHECK(bcache_discard(&big, 9, 1) == KERR_OK);
    big_reads = 0;
    KTEST_CHECK(big_byte(9) == 0 && big_reads == 1); /* the device's zeroes, not the old 77 */
    bcache_invalidate(&big);
    KTEST_CHECK(big_byte(9) == 0 && big_reads == 2);
}

/* A long random run of reads and writes, with flushes: every byte read is
 * what was last written there, and the device ends with all of it. */
static void test_a_long_random_run_on_a_large_cache(void) {
    big_setup();
    srand(8192);
    for (uint32_t i = 0; i < 200000u; i++) {
        uint64_t lba = (uint64_t)(rand() % (int)BIG_BLOCKS);
        if (rand() % 3 == 0) {
            big_set(lba, (uint8_t)(rand() % 255 + 1));
        } else if (big_byte(lba) != big_truth[lba]) {
            KTEST_CHECK(false);
            return;
        }
        if (i % 5000u == 0) {
            KTEST_CHECK(bcache_flush(&big) == KERR_OK);
        }
    }
    KTEST_CHECK(bcache_flush(&big) == KERR_OK);
    for (uint64_t lba = 0; lba < BIG_BLOCKS; lba++) {
        KTEST_CHECK(big_disk[lba * BS] == big_truth[lba]);
    }
}

/* A lock whose port promises "idle, and nobody else can come": a block in the cache is handed out
 * without taking it; a block that must be read, and any block while the port says busy, take it. */
static uint32_t lock_takes, lock_gives;
static bool lock_says_idle;

static void counted_take(void *self) {
    (void)self;
    lock_takes++;
}

static void counted_give(void *self) {
    (void)self;
    lock_gives++;
}

static bool counted_idle(void *self) {
    (void)self;
    return lock_says_idle;
}

static void test_a_cached_block_is_handed_out_without_the_lock_when_it_is_idle(void) {
    struct bbuf *b, *again;
    setup(false);
    lock_takes = lock_gives = 0;
    lock_says_idle = true;
    bcache_set_lock(&cache, (struct exclusion_port){.take = counted_take, .give = counted_give, .idle = counted_idle});
    KTEST_CHECK(bcache_get(&cache, 5, &b) == KERR_OK && lock_takes == 1u && lock_gives == 1u); /* read: the whole way */
    KTEST_CHECK(b->data[0] == 5u && b->refs == 1u);
    KTEST_CHECK(bcache_get(&cache, 5, &again) == KERR_OK && again == b && b->refs == 2u && lock_takes == 1u);
    bcache_put(&cache, again);
    lock_says_idle = false;
    KTEST_CHECK(bcache_get(&cache, 5, &again) == KERR_OK && again == b && lock_takes == 2u && lock_gives == 2u);
    bcache_put(&cache, again);
    bcache_put(&cache, b);
    bcache_set_lock(&cache, (struct exclusion_port){0});
}

int main(void) {
    KTEST_RUN(test_a_large_cache_refuses_what_it_cannot_be);
    KTEST_RUN(test_a_large_cache_keeps_as_many_blocks_as_it_has_slots);
    KTEST_RUN(test_a_reused_slot_is_found_under_its_new_block_only);
    KTEST_RUN(test_a_block_in_use_survives_the_others);
    KTEST_RUN(test_a_flush_of_more_dirty_blocks_than_one_look_finds);
    KTEST_RUN(test_a_discarded_or_invalidated_block_is_read_again);
    KTEST_RUN(test_a_long_random_run_on_a_large_cache);
    KTEST_RUN(test_a_range_flush_writes_only_its_blocks);
    KTEST_RUN(test_a_range_flush_refuses_and_keeps_failures);
    KTEST_RUN(test_the_write_ahead_range_goes_first_at_a_flush);
    KTEST_RUN(test_the_write_ahead_range_goes_first_at_eviction);
    KTEST_RUN(test_a_failed_write_ahead_holds_the_rest_back);
    KTEST_RUN(test_a_flush_writes_runs_together);
    KTEST_RUN(test_whole_blocks_go_straight_when_told);
    KTEST_RUN(test_whole_blocks_go_through_the_cache_otherwise);
    KTEST_RUN(test_without_a_gather_buffer_one_write_per_block);
    KTEST_RUN(test_a_failed_run_stays_dirty);
    KTEST_RUN(test_init_checks_its_arguments);
    KTEST_RUN(test_a_second_read_is_free);
    KTEST_RUN(test_out_of_range_is_refused);
    KTEST_RUN(test_pins_are_honoured);
    KTEST_RUN(test_eviction_writes_dirty_blocks_back);
    KTEST_RUN(test_a_check_is_remembered_until_the_block_is_read_again);
    KTEST_RUN(test_a_check_of_other_bytes_is_not_remembered);
    KTEST_RUN(test_a_write_of_only_the_blocks_wanted);
    KTEST_RUN(test_what_is_owed_a_whole_block);
    KTEST_RUN(test_the_dirty_list_follows_every_change);
    KTEST_RUN(test_the_least_recently_used_goes_first);
    KTEST_RUN(test_flush_writes_everything_once);
    KTEST_RUN(test_a_failed_read_leaves_nothing_behind);
    KTEST_RUN(test_a_failed_write_is_reported);
    KTEST_RUN(test_byte_access_spans_blocks);
    KTEST_RUN(test_byte_access_checks_the_end);
    KTEST_RUN(test_a_whole_block_write_reads_nothing);
    KTEST_RUN(test_a_read_only_device_refuses_writes);
    KTEST_RUN(test_invalidate_keeps_what_is_not_safe_to_drop);
    KTEST_RUN(test_discard_forgets_the_cached_copy);
    KTEST_RUN(test_discard_refuses_a_block_in_use);
    KTEST_RUN(test_discard_needs_a_device_that_can);
    KTEST_RUN(test_a_zeroed_get_does_not_read);
    KTEST_RUN(test_a_cached_block_is_handed_out_without_the_lock_when_it_is_idle);
    return ktest_failures();
}
