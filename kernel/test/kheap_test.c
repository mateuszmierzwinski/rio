/* kheap: a page-run block freed in pieces (plan K4) — every page given back
 * once, from the end, `between` between pieces; small blocks and misuse as
 * kheap_free. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "core/kheap.h"
#include "core/pmm.h"
#include "ktest.h"

#define POOL_PAGES 64u

static uint8_t *pool;
static uint32_t pool_next;
static uint32_t freed_pages[16], freed_at[16], frees;
static uint32_t betweens;

static int fake_alloc(void *self, uint32_t npages, void **virt) {
    (void)self;
    if (pool_next + npages > POOL_PAGES) {
        return KERR_NOMEM;
    }
    *virt = pool + (size_t)pool_next * PMM_PAGE_SIZE;
    pool_next += npages;
    return KERR_OK;
}

static void fake_free(void *self, void *virt, uint32_t npages) {
    (void)self;
    if (frees < 16u) {
        freed_at[frees] = (uint32_t)(((uint8_t *)virt - pool) / PMM_PAGE_SIZE);
        freed_pages[frees] = npages;
    }
    frees++;
}

static void count_between(void) {
    betweens++;
}

static struct kheap fresh(void) {
    struct kheap h;
    struct page_port port = {.alloc = fake_alloc, .free = fake_free, .self = NULL};
    if (pool == NULL) {
        pool = aligned_alloc(PMM_PAGE_SIZE, (size_t)POOL_PAGES * PMM_PAGE_SIZE);
    }
    pool_next = 0;
    frees = 0;
    betweens = 0;
    kheap_init(&h, &port);
    return h;
}

static void test_a_big_block_goes_back_in_pieces_from_its_end(void) {
    struct kheap h = fresh();
    void *p = kheap_alloc(&h, 9u * PMM_PAGE_SIZE); /* ten pages with the header */
    KTEST_CHECK(p != NULL);
    KTEST_CHECK(kheap_free_in_pieces(&h, p, 4u, count_between) == KERR_OK);
    KTEST_CHECK(frees == 3u && betweens == 2u);
    KTEST_CHECK(freed_at[0] == 6u && freed_pages[0] == 4u);
    KTEST_CHECK(freed_at[1] == 2u && freed_pages[1] == 4u);
    KTEST_CHECK(freed_at[2] == 0u && freed_pages[2] == 2u);
    KTEST_CHECK(h.live_bytes == 0u);
    /* Freed is freed: a second time is refused, as kheap_free refuses it. */
    KTEST_CHECK(kheap_free_in_pieces(&h, p, 4u, count_between) == KERR_INVAL);
}

static void test_one_piece_needs_no_between(void) {
    struct kheap h = fresh();
    void *p = kheap_alloc(&h, 2u * PMM_PAGE_SIZE);
    KTEST_CHECK(kheap_free_in_pieces(&h, p, 64u, count_between) == KERR_OK);
    KTEST_CHECK(frees == 1u && betweens == 0u && freed_pages[0] == 3u);
}

static void test_small_blocks_and_null_are_as_kheap_free(void) {
    struct kheap h = fresh();
    void *p = kheap_alloc(&h, 32u);
    KTEST_CHECK(p != NULL);
    KTEST_CHECK(kheap_free_in_pieces(&h, p, 4u, count_between) == KERR_OK);
    KTEST_CHECK(betweens == 0u);
    KTEST_CHECK(kheap_free_in_pieces(&h, NULL, 4u, count_between) == KERR_OK);
    p = kheap_alloc(&h, 9u * PMM_PAGE_SIZE);
    KTEST_CHECK(kheap_free_in_pieces(&h, p, 4u, NULL) == KERR_OK); /* no between: one free */
    KTEST_CHECK(betweens == 0u);
}

int main(void) {
    KTEST_RUN(test_a_big_block_goes_back_in_pieces_from_its_end);
    KTEST_RUN(test_one_piece_needs_no_between);
    KTEST_RUN(test_small_blocks_and_null_are_as_kheap_free);
    return ktest_failures();
}
