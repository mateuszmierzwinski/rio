#include <stdbool.h>

#include "core/pmm.h"

#include "core/types.h"

#include "core/errno.h"
#include "ktest.h"

#define BASE 0x40000000u
#define NPAGES 100u

static uint32_t bits[PMM_BITMAP_WORDS(NPAGES)];
static struct pmm p;

static void fresh(void) {
    pmm_init(&p, BASE, NPAGES, bits);
    pmm_release(&p, BASE, NPAGES * PMM_PAGE_SIZE);
}

static void test_starts_all_used(void) {
    phys_t phys;
    pmm_init(&p, BASE, NPAGES, bits);
    KTEST_CHECK(p.free == 0);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &phys) == KERR_NOMEM);
}

static void test_release_rounds_inward(void) {
    pmm_init(&p, BASE, NPAGES, bits);
    pmm_release(&p, BASE + 100, 3 * PMM_PAGE_SIZE);  /* touches 4 pages, 2 whole */
    KTEST_CHECK(p.free == 2);
    pmm_release(&p, BASE - PMM_PAGE_SIZE, 2 * PMM_PAGE_SIZE);  /* half outside */
    KTEST_CHECK(p.free == 3);
    pmm_release(&p, 0xfffff000u, 0x2000u);  /* wraps past 4 GiB: ignored, no overflow */
    KTEST_CHECK(p.free == 3);
}

static void test_reserve_rounds_outward(void) {
    fresh();
    pmm_reserve(&p, BASE + 100, 10);
    KTEST_CHECK(p.free == NPAGES - 1);
    pmm_reserve(&p, BASE + PMM_PAGE_SIZE - 1, 2);  /* straddles pages 0 and 1 */
    KTEST_CHECK(p.free == NPAGES - 2);
}

static void test_alloc_free_roundtrip(void) {
    phys_t a, b;
    fresh();
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &a) == KERR_OK);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &b) == KERR_OK);
    KTEST_CHECK(a != b && a >= BASE && b >= BASE);
    KTEST_CHECK(p.free == NPAGES - 2);
    KTEST_CHECK(pmm_free(&p, a, 1) == KERR_OK);
    KTEST_CHECK(pmm_free(&p, a, 1) == KERR_INVAL);  /* double free */
    KTEST_CHECK(p.free == NPAGES - 1);
}

static void test_aligned_runs(void) {
    phys_t a, b;
    fresh();
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &a) == KERR_OK);  /* frame 0 */
    KTEST_CHECK(pmm_alloc(&p, 2, 2, &b) == KERR_OK);
    KTEST_CHECK(((b - BASE) >> PMM_PAGE_SHIFT) % 2 == 0 && b != a);
    KTEST_CHECK(pmm_alloc(&p, 4, 4, &b) == KERR_OK);
    KTEST_CHECK(((b - BASE) >> PMM_PAGE_SHIFT) % 4 == 0);
}

static void test_exhaustion(void) {
    phys_t a;
    uint32_t n = 0;
    fresh();
    while (pmm_alloc(&p, 1, 0, &a) == KERR_OK) {
        n++;
    }
    KTEST_CHECK(n == NPAGES);
    KTEST_CHECK(pmm_free(&p, BASE + 50 * PMM_PAGE_SIZE, 1) == KERR_OK);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &a) == KERR_OK && a == BASE + 50 * PMM_PAGE_SIZE);
    KTEST_CHECK(pmm_alloc(&p, 101, 0, &a) == KERR_NOMEM);
    KTEST_CHECK(pmm_alloc(&p, 0, 0, &a) == KERR_NOMEM);
}

static void test_bad_frees(void) {
    fresh();
    KTEST_CHECK(pmm_free(&p, BASE - PMM_PAGE_SIZE, 1) == KERR_INVAL);
    KTEST_CHECK(pmm_free(&p, BASE + 1, 1) == KERR_INVAL);
    KTEST_CHECK(pmm_free(&p, BASE + NPAGES * PMM_PAGE_SIZE, 1) == KERR_INVAL);
    KTEST_CHECK(pmm_free(&p, BASE, NPAGES + 1) == KERR_INVAL);
    KTEST_CHECK(pmm_free(&p, BASE, 1) == KERR_INVAL);  /* free already */
}

/* Frames above 4 GiB, which is the reason this allocator's addresses widened.
 * A VisionFive 2 with 8 GiB has its top of memory past 0x2_0000_0000, so a
 * 32-bit physical address would wrap in the middle of the board's own RAM —
 * and the symptom would be an allocator handing out an address that already
 * belongs to something else, which is as bad as a bug gets. */
static void test_frames_above_four_gibibytes(void) {
    static uint32_t high_bits[PMM_BITMAP_WORDS(64)];
    struct pmm p;
    phys_t got = 0;
    const phys_t base = 0x240000000ull; /* 9 GiB: past where 32 bits reach */
    pmm_init(&p, base, 64, high_bits);
    pmm_release(&p, base, 64ull * PMM_PAGE_SIZE);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &got) == KERR_OK);
    KTEST_CHECK(got == base);
    KTEST_CHECK(got >> 32 == 2u); /* the high word survived */
    KTEST_CHECK(pmm_alloc(&p, 2, 2, &got) == KERR_OK);
    KTEST_CHECK(got == base + 2ull * PMM_PAGE_SIZE);
    KTEST_CHECK(pmm_free(&p, got, 2) == KERR_OK);
    /* And an address below the base is still rejected rather than wrapping
     * into a valid-looking index. */
    KTEST_CHECK(pmm_free(&p, 0x1000, 1) == KERR_INVAL);
    KTEST_CHECK(pmm_free(&p, base - PMM_PAGE_SIZE, 1) == KERR_INVAL);
}

/* **Frame indexes past 2^20**, the other half of the widening: the test above
 * has a high base and small indexes, so it never shifted an index of more
 * than 20 bits. `index << PMM_PAGE_SHIFT` in 32 bits wrapped every frame 4 GiB
 * or more above the base back to the bottom — on the 8 GiB board a 2 MiB
 * block at +4 GiB came out as the base itself (OpenSBI's PMP-protected
 * frames: the zero-ahead hart faulted and the board froze, 2026-12-15), and a
 * page there came out as a page somebody else already held. */
#define FOUR_GIB_PAGES (1u << 20)
#define HIGH_NPAGES (FOUR_GIB_PAGES + 1024u)
static uint32_t big_bits[PMM_BITMAP_WORDS(HIGH_NPAGES)];

static void test_frame_indexes_past_four_gibibytes(void) {
    struct pmm q;
    phys_t one = 0, block = 0;
    pmm_init(&q, BASE, HIGH_NPAGES, big_bits);
    pmm_release(&q, BASE, (uint64_t)HIGH_NPAGES * PMM_PAGE_SIZE);
    pmm_reserve(&q, BASE, (uint64_t)FOUR_GIB_PAGES * PMM_PAGE_SIZE); /* the low 4 GiB taken */
    KTEST_CHECK(pmm_alloc(&q, 512, 512, &block) == KERR_OK);
    KTEST_CHECK(block == BASE + (4ull << 30)); /* not BASE: the wrap */
    KTEST_CHECK(pmm_alloc(&q, 1, 0, &one) == KERR_OK);
    KTEST_CHECK(one >= BASE + (4ull << 30) && one != block);
    KTEST_CHECK(pmm_free(&q, block, 512) == KERR_OK);
    KTEST_CHECK(pmm_free(&q, one, 1) == KERR_OK);
}

/* ── sharing ───────────────────────────────────────────────────────────── */

static uint8_t refs[NPAGES];

/* A frame two address spaces hold is freed by neither until the second lets
 * go. Freeing it on the first would hand a page that is still mapped
 * somewhere back to the allocator, and the next allocation would be served
 * live memory — which is the failure this whole mechanism exists to stop. */
static void test_a_shared_frame_survives_one_free(void) {
    phys_t phys = 0;
    fresh();
    pmm_set_refcounts(&p, refs);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &phys) == KERR_OK);
    KTEST_CHECK(pmm_shares(&p, phys) == 1u);
    KTEST_CHECK(pmm_share(&p, phys) == KERR_OK);
    KTEST_CHECK(pmm_shares(&p, phys) == 2u);

    KTEST_CHECK(pmm_free(&p, phys, 1) == KERR_OK);
    KTEST_CHECK(pmm_shares(&p, phys) == 1u); /* still held, still allocated */
    {
        phys_t other = 0;
        KTEST_CHECK(pmm_alloc(&p, 1, 0, &other) == KERR_OK);
        KTEST_CHECK(other != phys); /* and not handed out again */
        KTEST_CHECK(pmm_free(&p, other, 1) == KERR_OK);
    }
    KTEST_CHECK(pmm_free(&p, phys, 1) == KERR_OK);
    KTEST_CHECK(pmm_shares(&p, phys) == 0u); /* the last one freed it */
}

static void test_sharing_needs_an_allocated_frame(void) {
    phys_t phys = 0;
    fresh();
    pmm_set_refcounts(&p, refs);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &phys) == KERR_OK);
    KTEST_CHECK(pmm_free(&p, phys, 1) == KERR_OK);
    KTEST_CHECK(pmm_share(&p, phys) == KERR_INVAL);      /* free */
    KTEST_CHECK(pmm_share(&p, BASE - PMM_PAGE_SIZE) == KERR_INVAL); /* not ours */
    KTEST_CHECK(pmm_share(&p, BASE + 1u) == KERR_INVAL);  /* not a frame */
}

/* Without somewhere to count, the allocator behaves exactly as it did
 * before: every allocated frame is held once and every free is a free. */
static void test_without_storage_nothing_changes(void) {
    phys_t phys = 0;
    fresh();
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &phys) == KERR_OK);
    KTEST_CHECK(pmm_shares(&p, phys) == 1u);
    KTEST_CHECK(pmm_share(&p, phys) == KERR_NOTSUP);
    KTEST_CHECK(pmm_free(&p, phys, 1) == KERR_OK);
    KTEST_CHECK(pmm_shares(&p, phys) == 0u);
}

/* A count that saturates leaks its frame rather than freeing it early. */
static void test_the_count_saturates_rather_than_wrapping(void) {
    phys_t phys = 0;
    fresh();
    pmm_set_refcounts(&p, refs);
    KTEST_CHECK(pmm_alloc(&p, 1, 0, &phys) == KERR_OK);
    for (uint32_t i = 0; i < 600u; i++) {
        KTEST_CHECK(pmm_share(&p, phys) == KERR_OK);
    }
    KTEST_CHECK(pmm_shares(&p, phys) == 256u); /* 255 + the allocation */
    for (uint32_t i = 0; i < 600u; i++) {
        (void)pmm_free(&p, phys, 1);
    }
    /* It is still allocated: leaked, not handed back while someone may
     * still hold it. */
    KTEST_CHECK(pmm_shares(&p, phys) != 0u || p.free < NPAGES);
}

/* The plain search: every aligned start, every frame of it. */
static uint32_t first_fit(const bool *used, uint32_t frames, uint32_t npages, uint32_t align) {
    for (uint32_t i = 0; i + npages <= frames; i += align) {
        uint32_t n = 0;
        while (n < npages && !used[i + n]) {
            n++;
        }
        if (n == npages) {
            return i;
        }
    }
    return frames;
}

/* The quick search finds what the plain one does, on maps of every density,
 * for aligned and unaligned runs, up to and past the last frame. */
static void test_a_run_is_the_first_that_fits(void) {
    enum { FRAMES = 203 };
    static const uint32_t aligns[] = {1, 2, 3, 8, 32, 64};
    uint32_t bitmap[PMM_BITMAP_WORDS(FRAMES)], rng = 1, differ = 0, found = 0;
    for (uint32_t round = 0; round < 20000; round++) {
        bool used[FRAMES];
        struct pmm p;
        phys_t at = 0;
        uint32_t density = round % 17, npages, align, want;
        pmm_init(&p, BASE, FRAMES, bitmap);
        for (uint32_t i = 0; i < FRAMES; i++) {
            rng = rng * 1664525u + 1013904223u;
            used[i] = (rng >> 20) % 16u < density && (i / 40u) % 2u == round % 2u;
            if (!used[i]) {
                pmm_release(&p, BASE + (phys_t)i * PMM_PAGE_SIZE, PMM_PAGE_SIZE);
            }
        }
        npages = 2u + (rng >> 8) % 70u;
        align = aligns[(rng >> 16) % 6u];
        want = npages > p.free ? FRAMES : first_fit(used, FRAMES, npages, align);
        if (pmm_alloc(&p, npages, align, &at) == KERR_OK) {
            differ += at != BASE + (phys_t)want * PMM_PAGE_SIZE;
            found++;
        } else {
            differ += want != FRAMES;
        }
    }
    KTEST_CHECK(differ == 0);
    KTEST_CHECK(found > 2000 && found < 19000); /* both answers were tried */
}

int main(void) {
    KTEST_RUN(test_starts_all_used);
    KTEST_RUN(test_release_rounds_inward);
    KTEST_RUN(test_reserve_rounds_outward);
    KTEST_RUN(test_alloc_free_roundtrip);
    KTEST_RUN(test_aligned_runs);
    KTEST_RUN(test_a_run_is_the_first_that_fits);
    KTEST_RUN(test_exhaustion);
    KTEST_RUN(test_bad_frees);
    KTEST_RUN(test_frames_above_four_gibibytes);
    KTEST_RUN(test_frame_indexes_past_four_gibibytes);
    KTEST_RUN(test_a_shared_frame_survives_one_free);
    KTEST_RUN(test_sharing_needs_an_allocated_frame);
    KTEST_RUN(test_without_storage_nothing_changes);
    KTEST_RUN(test_the_count_saturates_rather_than_wrapping);
    return ktest_failures();
}
