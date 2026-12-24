/* Which files' contents are held, and who holds them.
 *
 * A mistake here is one of two things, and neither fails loudly: bytes freed
 * while somebody still reads them (a program running another file's memory),
 * or a file that changed still found under its old contents. So each case
 * asks who would be handed what, and what would be freed, and when.
 */
#include "core/filecache.h"

#include <stddef.h>

#include "ktest.h"

static struct filecache c;
static uint32_t sz;
static const uint8_t a_bytes[8], b_bytes[8], c_bytes[8];

static void fresh(void) {
    c = (struct filecache){0};
}

/* An entry read and given back by its reader: READY and idle. */
static struct filecache_entry *cached(uint64_t ino, const uint8_t *bytes, uint32_t size) {
    struct filecache_entry *e = filecache_begin(&c, 1, ino);
    filecache_ready(&c, e, bytes, size);
    KTEST_CHECK(filecache_release(&c, e, &sz) == NULL);
    return e;
}

static void test_a_file_is_read_once_and_kept(void) {
    struct filecache_entry *e;
    fresh();
    KTEST_CHECK(filecache_find(&c, 1, 7) == NULL);
    e = filecache_begin(&c, 1, 7);
    KTEST_CHECK(e != NULL && e->state == FILECACHE_LOADING && e->holds == 1);
    KTEST_CHECK(filecache_find(&c, 1, 7) == e); /* a second asker finds the read in progress */
    filecache_ready(&c, e, a_bytes, 100);
    KTEST_CHECK(e->state == FILECACHE_READY && c.bytes == 100 && c.idle_bytes == 0);
    KTEST_CHECK(filecache_release(&c, e, &sz) == NULL); /* kept, though nobody holds it */
    KTEST_CHECK(c.idle_bytes == 100);
    KTEST_CHECK(filecache_find(&c, 1, 7) == e);
    filecache_hold(&c, e);
    KTEST_CHECK(e->holds == 1 && c.idle_bytes == 0 && c.hits == 1 && c.misses == 1);
}

static void test_volume_and_inode_both_name_it(void) {
    fresh();
    cached(7, a_bytes, 10);
    KTEST_CHECK(filecache_find(&c, 2, 7) == NULL); /* the same number on another volume */
    KTEST_CHECK(filecache_find(&c, 1, 8) == NULL);
}

static void test_a_changed_file_is_not_found_again(void) {
    struct filecache_entry *e;
    fresh();
    e = cached(7, a_bytes, 10);
    KTEST_CHECK(filecache_forget(&c, 1, 7, &sz) == a_bytes && sz == 10); /* idle: its bytes go now */
    KTEST_CHECK(filecache_find(&c, 1, 7) == NULL && c.bytes == 0 && c.idle_bytes == 0);
    KTEST_CHECK(e->state == FILECACHE_FREE);
    KTEST_CHECK(filecache_forget(&c, 1, 7, &sz) == NULL); /* nothing to forget */
}

static void test_a_held_file_outlives_its_change(void) {
    struct filecache_entry *e, *again;
    fresh();
    e = cached(7, a_bytes, 10);
    filecache_hold(&c, e);
    filecache_hold(&c, e);
    KTEST_CHECK(filecache_forget(&c, 1, 7, &sz) == NULL); /* two programs still read these bytes */
    KTEST_CHECK(filecache_find(&c, 1, 7) == NULL);
    again = filecache_begin(&c, 1, 7); /* the new contents, beside the old */
    KTEST_CHECK(again != NULL && again != e);
    filecache_ready(&c, again, b_bytes, 20);
    KTEST_CHECK(filecache_of(&c, a_bytes) == e && filecache_of(&c, b_bytes) == again);
    KTEST_CHECK(filecache_release(&c, e, &sz) == NULL);
    KTEST_CHECK(filecache_release(&c, e, &sz) == a_bytes && sz == 10); /* the last holder frees the old ones */
    KTEST_CHECK(filecache_of(&c, a_bytes) == NULL && c.bytes == 20);
    KTEST_CHECK(filecache_release(&c, e, &sz) == NULL); /* a free entry is not released twice */
}

static void test_forgotten_while_it_was_read(void) {
    struct filecache_entry *e;
    fresh();
    e = filecache_begin(&c, 1, 7);
    KTEST_CHECK(filecache_forget(&c, 1, 7, &sz) == NULL);
    KTEST_CHECK(filecache_find(&c, 1, 7) == NULL); /* who asks now reads for itself */
    filecache_ready(&c, e, a_bytes, 10);
    KTEST_CHECK(e->state == FILECACHE_STALE); /* its reader has what it read, and nobody else */
    KTEST_CHECK(filecache_release(&c, e, &sz) == a_bytes);
}

static void test_a_failed_read_leaves_nothing(void) {
    struct filecache_entry *e;
    fresh();
    e = filecache_begin(&c, 1, 7);
    filecache_fail(&c, e);
    KTEST_CHECK(filecache_find(&c, 1, 7) == NULL && e->state == FILECACHE_FREE && c.bytes == 0);
}

static void test_the_oldest_idle_one_goes_first(void) {
    struct filecache_entry *a, *b;
    uint32_t size = 0;
    fresh();
    a = cached(1, a_bytes, 10);
    b = cached(2, b_bytes, 20);
    cached(3, c_bytes, 30);
    filecache_hold(&c, a); /* a is in use, and used last */
    KTEST_CHECK(filecache_evict(&c, &size) == b_bytes && size == 20);
    KTEST_CHECK(filecache_evict(&c, &size) == c_bytes && size == 30);
    KTEST_CHECK(filecache_evict(&c, &size) == NULL); /* what is held is never evicted */
    KTEST_CHECK(a->state == FILECACHE_READY && c.bytes == 10 && c.evictions == 2);
    (void)b;
}

static void test_a_full_table_says_so(void) {
    fresh();
    for (uint32_t i = 0; i < FILECACHE_ENTRIES; i++) {
        KTEST_CHECK(filecache_begin(&c, 1, 100u + i) != NULL);
    }
    KTEST_CHECK(filecache_begin(&c, 1, 5) == NULL);
}

static void test_bytes_that_are_not_ours(void) {
    fresh();
    cached(1, a_bytes, 10);
    KTEST_CHECK(filecache_of(&c, b_bytes) == NULL);
    KTEST_CHECK(filecache_of(&c, NULL) == NULL); /* a free entry's NULL is nobody's */
}

int main(void) {
    KTEST_RUN(test_a_file_is_read_once_and_kept);
    KTEST_RUN(test_volume_and_inode_both_name_it);
    KTEST_RUN(test_a_changed_file_is_not_found_again);
    KTEST_RUN(test_a_held_file_outlives_its_change);
    KTEST_RUN(test_forgotten_while_it_was_read);
    KTEST_RUN(test_a_failed_read_leaves_nothing);
    KTEST_RUN(test_the_oldest_idle_one_goes_first);
    KTEST_RUN(test_a_full_table_says_so);
    KTEST_RUN(test_bytes_that_are_not_ours);
    return ktest_failures();
}
