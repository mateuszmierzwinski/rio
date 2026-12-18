/* bcache under a device that lets a second caller in while it waits.
 *
 * On the board a driver waiting for its interrupt releases the kernel lock
 * for the length of the transfer, so another thread can enter the same
 * cache in the middle of the first one's device call. These tests model
 * that with two host threads and a fake device whose first call holds its
 * "DMA" open until the other thread has entered the device too (or a
 * timeout says it never will). The device reads a write's buffer at the
 * *end* of the call and fills a read's buffer at the end, as DMA does.
 *
 * Each scenario runs twice: with the cache's lock (it must come out intact)
 * and without it — the control, which must show the corruption, or the test
 * is not able to see the bug it claims to guard against. */
#include "core/bcache.h"

#include <pthread.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>

#include "core/errno.h"
#include "ktest.h"

#define BS 512u
#define DEV_BLOCKS 16u
#define SLOTS 4u
#define HOLD_MS 300 /* how long the first call waits for a second caller */

/* The fake device and the rendezvous between the two callers. */
struct slowdev {
    uint8_t data[DEV_BLOCKS * BS];
    struct blockdev dev;
    pthread_mutex_t mu; /* protects every field below */
    pthread_cond_t cv;
    bool first_taken;  /* the first device call has started */
    bool first_inside; /* ... and is holding its transfer open */
    uint32_t others;   /* device calls that started while it was */
    bool torn;         /* a write's buffer changed under its own transfer */
    void (*during_write)(void); /* single-threaded hook; NULL: none */
};

static struct slowdev sd;

/* Whether this call is the one that holds its transfer open. */
static bool enter(void) {
    bool first;
    pthread_mutex_lock(&sd.mu);
    first = !sd.first_taken;
    sd.first_taken = true;
    if (first) {
        sd.first_inside = true;
    } else if (sd.first_inside) {
        sd.others++;
    }
    pthread_cond_broadcast(&sd.cv);
    pthread_mutex_unlock(&sd.mu);
    return first;
}

/* The first call's open transfer: waits for a second caller, or HOLD_MS. */
static void hold_open(void) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += (long)HOLD_MS * 1000000L;
    until.tv_sec += until.tv_nsec / 1000000000L;
    until.tv_nsec %= 1000000000L;
    pthread_mutex_lock(&sd.mu);
    while (sd.others == 0 && pthread_cond_timedwait(&sd.cv, &sd.mu, &until) == 0) {
    }
    sd.first_inside = false;
    pthread_mutex_unlock(&sd.mu);
}

static int slow_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    if (enter()) {
        hold_open();
    }
    memcpy(buf, sd.data + lba * BS, (size_t)count * BS); /* the DMA lands last */
    return KERR_OK;
}

static uint8_t snapshot[DEV_BLOCKS * BS];

static int slow_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    if (sd.during_write != NULL) {
        sd.during_write();
    }
    if (enter()) {
        memcpy(snapshot, buf, (size_t)count * BS);
        hold_open();
        if (memcmp(snapshot, buf, (size_t)count * BS) != 0) {
            sd.torn = true; /* another caller refilled the buffer mid-transfer */
        }
    }
    memcpy(sd.data + lba * BS, buf, (size_t)count * BS); /* the DMA reads last */
    return KERR_OK;
}

static int slow_flush(void *self) {
    (void)self;
    return KERR_OK;
}

/* A mutex as the cache's lock — what irqwait_device is on the board. */
static pthread_mutex_t cache_mu = PTHREAD_MUTEX_INITIALIZER;
static void mutex_take(void *self) {
    pthread_mutex_lock(self);
}
static void mutex_give(void *self) {
    pthread_mutex_unlock(self);
}

static struct bcache cache;
static uint8_t cache_mem[SLOTS * BS];
static uint8_t gather_mem[SLOTS * BS];

/* Block n of the device is full of n; the cache optionally locked. */
static void setup(bool locked) {
    memset(sd.data, 0, sizeof sd.data);
    for (uint32_t i = 0; i < DEV_BLOCKS; i++) {
        memset(sd.data + i * BS, (int)i, BS);
    }
    sd.dev = (struct blockdev){.read = slow_read, .write = slow_write, .flush = slow_flush,
                               .self = &sd, .block_size = BS, .blocks = DEV_BLOCKS};
    sd.first_taken = true; /* disarmed: a race arms it with arm_the_race */
    sd.first_inside = sd.torn = false;
    sd.others = 0;
    sd.during_write = NULL;
    KTEST_CHECK(bcache_init(&cache, &sd.dev, cache_mem, SLOTS) == KERR_OK);
    bcache_set_gather(&cache, gather_mem, SLOTS);
    if (locked) {
        bcache_set_lock(&cache, (struct exclusion_port){.take = mutex_take,
                                                        .give = mutex_give,
                                                        .self = &cache_mu});
    }
}

/* The next device call holds its transfer open for a second caller. */
static void arm_the_race(void) {
    sd.first_taken = false;
}

/* Waits until the first device call is holding its transfer open. */
static void wait_for_the_first_inside(void) {
    pthread_mutex_lock(&sd.mu);
    while (!sd.first_inside) {
        pthread_cond_wait(&sd.cv, &sd.mu);
    }
    pthread_mutex_unlock(&sd.mu);
}

/* Dirties block lba with the byte `fill`, through a pin. */
static void dirty_with(uint64_t lba, uint8_t fill) {
    struct bbuf *b = NULL;
    KTEST_CHECK(bcache_get(&cache, lba, &b) == KERR_OK);
    memset(b->data, fill, BS);
    bcache_dirty(b);
    bcache_put(&cache, b);
}

static bool block_is(uint64_t lba, uint8_t fill) {
    for (uint32_t i = 0; i < BS; i++) {
        if (sd.data[lba * BS + i] != fill) {
            return false;
        }
    }
    return true;
}

/* ── two flushes on one gather buffer ─────────────────────────────────── */

static void *flush_the_other_run(void *arg) {
    (void)arg;
    wait_for_the_first_inside();
    KTEST_CHECK(bcache_flush_range(&cache, 2, 2) == KERR_OK);
    return NULL;
}

/* Blocks 0-1 and 2-3 dirty as two runs; one thread flushes each. Returns
 * whether the first run's transfer was torn or landed with wrong bytes. */
static bool two_flushes_corrupt(bool locked) {
    pthread_t other;
    setup(locked);
    dirty_with(0, 0xa0);
    dirty_with(1, 0xa1);
    dirty_with(2, 0xb2);
    dirty_with(3, 0xb3);
    arm_the_race(); /* the gets above were reads; the race is the writes */
    pthread_create(&other, NULL, flush_the_other_run, NULL);
    KTEST_CHECK(bcache_flush_range(&cache, 0, 2) == KERR_OK);
    pthread_join(other, NULL);
    return sd.torn || !block_is(0, 0xa0) || !block_is(1, 0xa1) || !block_is(2, 0xb2) ||
           !block_is(3, 0xb3);
}

static void test_a_second_flush_waits_for_the_first_to_finish(void) {
    KTEST_CHECK(!two_flushes_corrupt(true));
}

/* The control: without the lock the second flush refills the gather buffer
 * while the first's transfer is still reading it — the board's symptom, a
 * block written at the right place with another block's bytes. */
static void test_control_without_the_lock_the_gather_buffer_is_torn(void) {
    KTEST_CHECK(two_flushes_corrupt(false));
}

/* ── two misses racing for one slot ───────────────────────────────────── */

static struct bbuf *other_buf;
static uint8_t other_saw[BS];

static void *get_block_five(void *arg) {
    (void)arg;
    wait_for_the_first_inside();
    KTEST_CHECK(bcache_get(&cache, 5, &other_buf) == KERR_OK);
    memcpy(other_saw, other_buf->data, BS);
    return NULL;
}

/* One thread reads block 1, the other block 5, from a cold cache. Returns
 * whether either got a buffer holding the other's block. */
static bool two_misses_cross(bool locked) {
    pthread_t other;
    struct bbuf *mine = NULL;
    bool crossed;
    setup(locked);
    arm_the_race();
    pthread_create(&other, NULL, get_block_five, NULL);
    KTEST_CHECK(bcache_get(&cache, 1, &mine) == KERR_OK);
    pthread_join(other, NULL);
    crossed = mine == NULL || mine == other_buf || mine->data[0] != 1 || other_saw[0] != 5 ||
              other_buf->data[0] != 5;
    bcache_put(&cache, mine);
    bcache_put(&cache, other_buf);
    return crossed;
}

static void test_a_slot_being_filled_is_nobody_elses(void) {
    KTEST_CHECK(!two_misses_cross(true));
}

/* The control: unlocked, the second miss picks the slot the first is still
 * filling (it is not yet valid and not yet pinned) and both end up holding
 * one buffer with one block's bytes under two block numbers. */
static void test_control_without_the_lock_two_misses_share_a_slot(void) {
    KTEST_CHECK(two_misses_cross(false));
}

/* ── two misses on the same block (two readers under a shared XFS lock) ── */

static void *get_block_one(void *arg) {
    (void)arg;
    wait_for_the_first_inside();
    KTEST_CHECK(bcache_get(&cache, 1, &other_buf) == KERR_OK);
    memcpy(other_saw, other_buf->data, BS);
    return NULL;
}

/* Both threads read block 1 from a cold cache. Returns whether they ended
 * up with one buffer, read once, holding block 1. */
static bool two_misses_share_one_fill(bool locked) {
    pthread_t other;
    struct bbuf *mine = NULL;
    bool one;
    uint64_t misses_before;
    setup(locked);
    misses_before = cache.misses;
    arm_the_race();
    pthread_create(&other, NULL, get_block_one, NULL);
    KTEST_CHECK(bcache_get(&cache, 1, &mine) == KERR_OK);
    pthread_join(other, NULL);
    one = mine == other_buf && mine->data[0] == 1 && other_saw[0] == 1 &&
          cache.misses - misses_before == 1u;
    bcache_put(&cache, mine);
    bcache_put(&cache, other_buf);
    return one;
}

/* The volume lock lets readers in together (ROADMAP §3 L1), so two of them
 * miss on one block: the second waits for the first's fill and takes its
 * buffer — one slot, one read. */
static void test_two_readers_missing_one_block_share_its_fill(void) {
    KTEST_CHECK(two_misses_share_one_fill(true));
}

/* The control: unlocked, the second does not see the slot being filled (not
 * yet valid) and fills another — block 1 cached twice, two copies to diverge. */
static void test_control_without_the_lock_one_block_is_cached_twice(void) {
    KTEST_CHECK(!two_misses_share_one_fill(false));
}

/* ── a block changed while the device has it ──────────────────────────── */

static struct bbuf *held;

static void change_the_held_block(void) {
    held->data[0] = 0x77;
    bcache_dirty(held);
}

/* A holder that changes its pinned block during the write must leave it
 * dirty: the device may have read the old bytes. Clearing `dirty` after
 * the call lost the change for good. */
static void test_a_block_changed_during_its_write_stays_dirty(void) {
    setup(true);
    KTEST_CHECK(bcache_get(&cache, 3, &held) == KERR_OK);
    held->data[0] = 0x55;
    bcache_dirty(held);
    sd.during_write = change_the_held_block;
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(held->dirty);
    sd.during_write = NULL;
    KTEST_CHECK(bcache_flush(&cache) == KERR_OK);
    KTEST_CHECK(!held->dirty);
    KTEST_CHECK(sd.data[3 * BS] == 0x77);
    bcache_put(&cache, held);
}

/* The same through a run of two (the gather path). */
static void test_a_run_changed_during_its_write_stays_dirty(void) {
    setup(true);
    dirty_with(6, 0x66);
    KTEST_CHECK(bcache_get(&cache, 7, &held) == KERR_OK);
    held->data[0] = 0x55;
    bcache_dirty(held);
    sd.during_write = change_the_held_block;
    KTEST_CHECK(bcache_flush_range(&cache, 6, 2) == KERR_OK);
    KTEST_CHECK(held->dirty);
    sd.during_write = NULL;
    KTEST_CHECK(bcache_flush_range(&cache, 6, 2) == KERR_OK);
    KTEST_CHECK(sd.data[7 * BS] == 0x77 && block_is(6, 0x66));
    bcache_put(&cache, held);
}

int main(void) {
    pthread_mutex_init(&sd.mu, NULL);
    pthread_cond_init(&sd.cv, NULL);
    KTEST_RUN(test_a_second_flush_waits_for_the_first_to_finish);
    KTEST_RUN(test_control_without_the_lock_the_gather_buffer_is_torn);
    KTEST_RUN(test_a_slot_being_filled_is_nobody_elses);
    KTEST_RUN(test_control_without_the_lock_two_misses_share_a_slot);
    KTEST_RUN(test_two_readers_missing_one_block_share_its_fill);
    KTEST_RUN(test_control_without_the_lock_one_block_is_cached_twice);
    KTEST_RUN(test_a_block_changed_during_its_write_stays_dirty);
    KTEST_RUN(test_a_run_changed_during_its_write_stays_dirty);
    return ktest_failures();
}
