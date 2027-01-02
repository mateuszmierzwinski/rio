/* Files' contents in memory, against a model.
 *
 * A wrong answer here is a program reading what it did not write, or a
 * file on disk that is not what was written. So every read is compared with
 * a plain array holding what programs should see, and after every flush the
 * filesystem (another array, behind the ports) with the same, through a
 * long random run of reads, writes, truncates, flushes, evictions, changes
 * behind the cache and holders coming and going.
 */
#include "core/pagecache.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define FILE_MAX (192u * 1024u)
#define INOS 3u

/* The filesystem behind the ports: each inode's bytes and length. */
static struct {
    uint8_t bytes[FILE_MAX];
    uint64_t size;
    bool gone;
} disk[INOS + 1u];

/* What programs should see. */
static struct {
    uint8_t bytes[FILE_MAX];
    uint64_t size;
} truth[INOS + 1u];

static uint32_t pages_out, fs_reads, fs_writes;
static bool fail_writes;

static int page_new(void *self, uint64_t *token) {
    void *p = aligned_alloc(PAGECACHE_PAGE, PAGECACHE_PAGE);
    (void)self;
    memset(p, 0, PAGECACHE_PAGE);
    pages_out++;
    *token = (uint64_t)(uintptr_t)p;
    return KERR_OK;
}

static void page_free(void *self, uint64_t token) {
    (void)self;
    pages_out--;
    free((void *)(uintptr_t)token);
}

static uint8_t *page_bytes(void *self, uint64_t token) {
    (void)self;
    return (uint8_t *)(uintptr_t)token;
}

static bool page_shared(void *self, uint64_t token) {
    (void)self, (void)token;
    return false;
}

static void *table_new(void *self, uint32_t bytes) {
    (void)self;
    return calloc(1, bytes);
}

static void table_free(void *self, void *table) {
    (void)self;
    free(table);
}

static int fs_read(void *self, uint64_t volume, uint64_t ino, uint64_t off, uint8_t *buf, uint32_t len,
                   uint32_t *got) {
    (void)self, (void)volume;
    fs_reads++;
    *got = off >= disk[ino].size ? 0u : (disk[ino].size - off < len ? (uint32_t)(disk[ino].size - off) : len);
    memcpy(buf, disk[ino].bytes + off, *got);
    return KERR_OK;
}

static int fs_write(void *self, uint64_t volume, uint64_t ino, uint64_t off, const uint8_t *buf, uint32_t len) {
    (void)self, (void)volume;
    if (fail_writes) {
        return KERR_IO;
    }
    fs_writes++;
    if (off > disk[ino].size) {
        memset(disk[ino].bytes + disk[ino].size, 0, off - disk[ino].size); /* a hole reads as zeroes */
    }
    memcpy(disk[ino].bytes + off, buf, len);
    disk[ino].size = off + len > disk[ino].size ? off + len : disk[ino].size;
    return KERR_OK;
}

static int fs_truncate(void *self, uint64_t volume, uint64_t ino, uint64_t size) {
    (void)self, (void)volume;
    if (size > disk[ino].size) {
        memset(disk[ino].bytes + disk[ino].size, 0, size - disk[ino].size);
    }
    disk[ino].size = size;
    return KERR_OK;
}

static int fs_size(void *self, uint64_t volume, uint64_t ino, uint64_t *size) {
    (void)self, (void)volume;
    *size = disk[ino].size;
    return disk[ino].gone ? KERR_NOENT : KERR_OK;
}

static void no_wait(void *self) {
    (void)self;
    abort(); /* one thread: nobody else can be inside a file */
}

static void no_hold(void *self, int delta) {
    (void)self, (void)delta;
}

static const struct pagecache_ports ports = {
    .page_new = page_new, .page_free = page_free, .page_bytes = page_bytes, .page_shared = page_shared,
    .table_new = table_new, .table_free = table_free, .read = fs_read, .write = fs_write,
    .truncate = fs_truncate, .size = fs_size, .wait = no_wait, .hold = no_hold,
};

static struct pagecache cache;
static struct pagecache_file *held[INOS + 1u];

static void start(void) {
    memset(disk, 0, sizeof disk);
    memset(truth, 0, sizeof truth);
    memset(held, 0, sizeof held);
    fail_writes = false;
    pages_out = 0; /* an earlier test's pages are simply left */
    pagecache_init(&cache, &ports);
}

static struct pagecache_file *file(uint64_t ino) {
    if (held[ino] == NULL) {
        KTEST_CHECK(pagecache_hold(&cache, 7, ino, disk[ino].size, &held[ino]) == KERR_OK);
    }
    return held[ino];
}

static void do_write(uint64_t ino, uint64_t off, uint32_t n, uint8_t seed) {
    static uint8_t buf[FILE_MAX];
    for (uint32_t i = 0; i < n; i++) {
        buf[i] = (uint8_t)(seed + i * 7u);
    }
    KTEST_CHECK(pagecache_write(&cache, file(ino), off, buf, n) == (int32_t)n);
    if (off > truth[ino].size) {
        memset(truth[ino].bytes + truth[ino].size, 0, off - truth[ino].size);
    }
    memcpy(truth[ino].bytes + off, buf, n);
    truth[ino].size = off + n > truth[ino].size ? off + n : truth[ino].size;
}

static void do_truncate(uint64_t ino, uint64_t size) {
    KTEST_CHECK(pagecache_truncate(&cache, file(ino), size) == KERR_OK);
    if (size > truth[ino].size) {
        memset(truth[ino].bytes + truth[ino].size, 0, size - truth[ino].size);
    }
    truth[ino].size = size;
}

/* A taker that, every other time it is made ready, has the cache give a page up: what the kernel's does
 * when the program's own pages need memory. */
static uint32_t takers_made_ready;
static bool takers_give_pages_up; /* only where no test counts the reads from the disk */

static int taker_ready(void *self, uint32_t done, uint32_t n) {
    (void)self, (void)done, (void)n;
    if (takers_give_pages_up && ++takers_made_ready % 2u == 0) {
        (void)pagecache_shrink(&cache, 4u);
    }
    return KERR_OK;
}

static void taker_takes(void *self, uint32_t done, const uint8_t *bytes, uint32_t n) {
    memcpy((uint8_t *)self + done, bytes, n);
}

/* Whether a read of [off, off + n) gives what programs should see, through a buffer and straight from the
 * pages both. */
static bool reads_right(uint64_t ino, uint64_t off, uint32_t n) {
    static uint8_t buf[FILE_MAX], straight[FILE_MAX];
    const struct pagecache_taker taker = {taker_ready, taker_takes, straight};
    uint64_t size = 0;
    uint32_t want = off >= truth[ino].size ? 0u : (truth[ino].size - off < n ? (uint32_t)(truth[ino].size - off) : n);
    int32_t got = pagecache_read(&cache, file(ino), off, buf, n);
    int32_t taken = pagecache_read_to(&cache, file(ino), off, n, &taker);
    return pagecache_size(&cache, file(ino), &size) == KERR_OK && size == truth[ino].size &&
           got == (int32_t)want && memcmp(buf, truth[ino].bytes + off, want) == 0 && taken == (int32_t)want &&
           memcmp(straight, truth[ino].bytes + off, want) == 0;
}

static bool disk_is_the_truth(uint64_t ino) {
    return disk[ino].size == truth[ino].size && memcmp(disk[ino].bytes, truth[ino].bytes, truth[ino].size) == 0;
}

static void test_a_write_is_read_back_and_reaches_the_disk_at_a_flush(void) {
    start();
    do_write(1, 100, 5000, 3);
    KTEST_CHECK(reads_right(1, 0, 8192));
    KTEST_CHECK(disk[1].size == 0 && fs_writes == 0); /* nothing yet: the write only dirtied pages */
    KTEST_CHECK(cache.dirty == 2);
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_OK);
    KTEST_CHECK(disk_is_the_truth(1) && cache.dirty == 0);
}

static void test_a_file_read_again_is_not_read_from_the_disk_again(void) {
    start();
    memset(disk[1].bytes, 0x5a, 20000);
    disk[1].size = truth[1].size = 20000;
    memset(truth[1].bytes, 0x5a, 20000);
    fs_reads = 0;
    KTEST_CHECK(reads_right(1, 0, 20000));
    KTEST_CHECK(fs_reads == 5);
    KTEST_CHECK(reads_right(1, 0, 20000) && reads_right(1, 4000, 9000));
    KTEST_CHECK(fs_reads == 5);
}

static void test_a_page_written_whole_is_not_read_first(void) {
    start();
    memset(disk[1].bytes, 1, 8192);
    disk[1].size = truth[1].size = 8192;
    memset(truth[1].bytes, 1, 8192);
    fs_reads = 0;
    do_write(1, 4096, 4096, 9);
    KTEST_CHECK(fs_reads == 0);
    do_write(1, 10, 20, 9); /* a part of a page the disk has: the rest is read */
    KTEST_CHECK(fs_reads == 1 && reads_right(1, 0, 8192));
}

static void test_what_a_truncate_cut_never_comes_back(void) {
    start();
    memset(disk[1].bytes, 0x77, 12000);
    disk[1].size = truth[1].size = 12000;
    memset(truth[1].bytes, 0x77, 12000);
    do_truncate(1, 5000);
    do_truncate(1, 12000); /* grown again before any flush: zeroes, not the disk's old bytes */
    KTEST_CHECK(reads_right(1, 0, 12000));
    KTEST_CHECK(pagecache_shrink(&cache, 100) > 0); /* and not after the pages went either */
    KTEST_CHECK(reads_right(1, 0, 12000));
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_OK && disk_is_the_truth(1));
}

static void test_the_pages_outlive_their_last_holder(void) {
    start();
    do_write(2, 0, 9000, 1);
    KTEST_CHECK(pagecache_release(&cache, held[2]) == KERR_OK);
    held[2] = NULL;
    KTEST_CHECK(cache.dirty == 3 && disk[2].size == 0); /* still only in memory: the flusher's to write */
    fs_reads = 0;
    KTEST_CHECK(reads_right(2, 0, 9000) && fs_reads == 0);
    KTEST_CHECK(pagecache_flush_all(&cache, false) == KERR_OK && disk_is_the_truth(2));
}

static void test_a_change_behind_the_cache_is_seen(void) {
    start();
    do_write(1, 0, 6000, 4);
    pagecache_invalidate(&cache, 7, 1); /* the kernel is about to write the file by path */
    KTEST_CHECK(disk_is_the_truth(1)); /* what programs wrote went first */
    memset(disk[1].bytes, 0x11, 3000);
    disk[1].size = truth[1].size = 3000;
    memset(truth[1].bytes, 0x11, 3000);
    KTEST_CHECK(reads_right(1, 0, 8192));
}

static void test_a_removed_file_is_dropped_unwritten(void) {
    start();
    do_write(3, 0, 5000, 2);
    KTEST_CHECK(pagecache_release(&cache, held[3]) == KERR_OK); /* nobody holds it when it is removed */
    fs_writes = 0;
    pagecache_discard(&cache, 7, 3);
    held[3] = NULL;
    KTEST_CHECK(fs_writes == 0 && pagecache_find(&cache, 7, 3) == NULL);
}

static void test_a_failed_write_keeps_the_page_dirty(void) {
    start();
    do_write(1, 0, 4096, 6);
    fail_writes = true;
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_IO && cache.dirty == 1);
    fail_writes = false;
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_OK && cache.dirty == 0 && disk_is_the_truth(1));
}

static void test_only_clean_pages_are_evicted(void) {
    start();
    do_write(1, 0, 3 * 4096, 5);
    KTEST_CHECK(pagecache_shrink(&cache, 100) == 0); /* all dirty */
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_OK);
    KTEST_CHECK(pagecache_shrink(&cache, 2) == 2 && cache.pages == 1);
    KTEST_CHECK(reads_right(1, 0, 3 * 4096));
}

static void test_a_mapped_page_is_kept_and_written_whole(void) {
    uint64_t token = 0;
    start();
    do_write(1, 0, 4096, 5);
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_OK);
    KTEST_CHECK(pagecache_page(&cache, file(1), 0, &token) == KERR_OK);
    file(1)->storers++;
    KTEST_CHECK(pagecache_shrink(&cache, 100) == 0);
    page_bytes(NULL, token)[7] = 0x42; /* a store through the mapping: nobody is told */
    truth[1].bytes[7] = 0x42;
    KTEST_CHECK(pagecache_flush(&cache, file(1), false) == KERR_OK && !disk_is_the_truth(1)); /* not when not asked */
    KTEST_CHECK(pagecache_flush(&cache, file(1), true) == KERR_OK && disk_is_the_truth(1));
}

static void one_random_step(void) {
    uint64_t ino = 1u + (uint64_t)(rand() % (int)INOS);
    uint64_t off = (uint64_t)(rand() % (int)(FILE_MAX - 40000u));
    uint32_t n = 1u + (uint32_t)(rand() % 30000);
    switch (rand() % 12) {
    case 0: case 1: case 2: do_write(ino, off, n, (uint8_t)rand()); break;
    case 3: do_truncate(ino, off); break;
    case 4: KTEST_CHECK(pagecache_flush(&cache, file(ino), true) == KERR_OK && disk_is_the_truth(ino)); break;
    case 5: (void)pagecache_shrink(&cache, (uint32_t)(rand() % 20)); break;
    case 6:
        KTEST_CHECK(pagecache_release(&cache, file(ino)) == KERR_OK);
        held[ino] = NULL;
        break;
    case 7:
        pagecache_invalidate(&cache, 7, ino);
        KTEST_CHECK(disk_is_the_truth(ino));
        break;
    default: KTEST_CHECK(reads_right(ino, off, n)); break;
    }
}

static void test_a_long_random_run_agrees_with_the_model(void) {
    takers_give_pages_up = true;
    start();
    srand(20261224);
    for (uint32_t i = 0; i < 40000u; i++) {
        one_random_step();
    }
    KTEST_CHECK(pagecache_flush_all(&cache, true) == KERR_OK);
    for (uint64_t ino = 1; ino <= INOS; ino++) {
        KTEST_CHECK(disk_is_the_truth(ino) && reads_right(ino, 0, FILE_MAX));
    }
    KTEST_CHECK(cache.pages == pages_out);
}

int main(void) {
    KTEST_RUN(test_a_write_is_read_back_and_reaches_the_disk_at_a_flush);
    KTEST_RUN(test_a_file_read_again_is_not_read_from_the_disk_again);
    KTEST_RUN(test_a_page_written_whole_is_not_read_first);
    KTEST_RUN(test_what_a_truncate_cut_never_comes_back);
    KTEST_RUN(test_the_pages_outlive_their_last_holder);
    KTEST_RUN(test_a_change_behind_the_cache_is_seen);
    KTEST_RUN(test_a_removed_file_is_dropped_unwritten);
    KTEST_RUN(test_a_failed_write_keeps_the_page_dirty);
    KTEST_RUN(test_only_clean_pages_are_evicted);
    KTEST_RUN(test_a_mapped_page_is_kept_and_written_whole);
    KTEST_RUN(test_a_long_random_run_agrees_with_the_model);
    return ktest_failures();
}
