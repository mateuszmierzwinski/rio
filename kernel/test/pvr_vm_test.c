/* What is mapped in an address space of the GPU (drivers/pvr/pvr_vm.h):
 * overlaps as Linux cuts them, what is held until the GPU was told, failures,
 * and a long random run against a list of pages. */
#include "drivers/pvr/pvr_vm.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "drivers/pvr/pvr_heaps.h"
#include "ktest.h"

#define PAGE 4096ull
#define BASE 0x8000000000ull

static uint32_t tables, records, frames;
static int32_t left; /* allocations until they fail; -1 never */
static uint32_t next_frame;

static bool may(void) {
    if (left == 0) {
        return false;
    }
    left -= left > 0 ? 1 : 0;
    return true;
}

static int table(struct pvr_table_memory *t) {
    if (!may()) {
        return KERR_NOMEM;
    }
    t->cpu = calloc(1, 4096);
    t->phys = 0x200000000ull + PAGE * next_frame++;
    tables++;
    return KERR_OK;
}

static void untable(struct pvr_table_memory *t) {
    free(t->cpu);
    tables--;
}

static void *record(uint32_t bytes) {
    void *p = may() ? calloc(1, bytes) : NULL;
    records += p != NULL ? 1u : 0u;
    return p;
}

static void unrecord(void *p) {
    records -= p != NULL ? 1u : 0u;
    free(p);
}

/* Areas of scattered frames: every other one. */
static void *area_record(uint32_t bytes) {
    return calloc(1, bytes);
}

static int take(uint32_t pages, phys_t *phys) {
    static uint32_t n;
    n += 2;
    *phys = 0x40000000ull + PAGE * n;
    frames += pages;
    return KERR_OK;
}

static void give(phys_t phys, uint32_t pages) {
    (void)phys;
    frames -= pages;
}

static void nothing(phys_t phys, uint64_t bytes) {
    (void)phys;
    (void)bytes;
}

static const struct pvr_mmu_ports ports = {table, untable, record, unrecord};
static struct pvr_vm vm;
static struct area *a, *b;

static struct area *make_area(uint32_t pages) {
    const struct area_request want = {.name = "t", .bytes = pages * PAGE, .lock = AREA_FULL_LOCK};
    struct area *out = NULL;
    KTEST_CHECK(area_create(&want, &out) == KERR_OK);
    return out;
}

static void start(void) {
    static const struct area_ports area_ports = {
        .alloc = area_record, .release = free, .take = take, .give = give, .flush = nothing};
    kobject_init();
    area_init(&area_ports);
    tables = records = frames = 0;
    left = -1;
    KTEST_CHECK(pvr_vm_init(&vm, &ports) == KERR_OK);
    a = make_area(16);
    b = make_area(16);
}

static void finish(void) {
    pvr_vm_fini(&vm);
    (void)area_delete(a);
    (void)area_delete(b);
    KTEST_CHECK(tables == 0 && records == 0 && frames == 0 && area_stats().live == 0);
}

/* Page n of the space shows page m of that area; or nothing, for NULL. */
static bool shows(uint64_t n, const struct area *area, uint64_t m) {
    struct pvr_mmu_walk w;
    phys_t phys = 0;
    uint64_t run;
    int rc = pvr_mmu_walk(&vm.mmu, BASE + n * PAGE, &w);
    const struct pvr_region *r = pvr_vm_region(&vm, BASE + n * PAGE);
    if (area == NULL) {
        return rc == KERR_NOENT && r == NULL;
    }
    (void)area_phys(area, m * PAGE, &phys, &run);
    return rc == KERR_OK && w.phys == phys && r != NULL && r->area == area &&
           r->offset + (BASE + n * PAGE - r->at) == m * PAGE;
}

static int map(uint64_t n, uint64_t pages, struct area *area, uint64_t m) {
    return pvr_vm_map(&vm, BASE + n * PAGE, pages * PAGE, area, m * PAGE, 0);
}

static int unmap(uint64_t n, uint64_t pages) {
    return pvr_vm_unmap(&vm, BASE + n * PAGE, pages * PAGE);
}

static uint32_t regions(void) {
    uint32_t n = 0;
    for (const struct pvr_region *r = vm.regions; r != NULL; r = r->next) {
        KTEST_CHECK(r->next == NULL || r->at + r->bytes <= r->next->at);
        n++;
    }
    return n;
}

static void test_cut_in_two(void) {
    start();
    KTEST_CHECK(map(0, 10, a, 2) == KERR_OK && map(4, 2, b, 7) == KERR_OK && regions() == 3);
    KTEST_CHECK(shows(0, a, 2) && shows(3, a, 5) && shows(4, b, 7) && shows(5, b, 8) && shows(6, a, 8));
    KTEST_CHECK(shows(9, a, 11) && shows(10, NULL, 0));
    KTEST_CHECK(unmap(0, 10) == KERR_NOENT && unmap(0, 3) == KERR_NOENT && unmap(6, 5) == KERR_NOENT);
    KTEST_CHECK(pvr_vm_region_below(&vm, BASE) == NULL && pvr_vm_region_below(&vm, BASE + 4 * PAGE)->at == BASE);
    KTEST_CHECK(pvr_vm_region_below(&vm, BASE + 99 * PAGE)->at == BASE + 6 * PAGE);
    KTEST_CHECK(unmap(0, 4) == KERR_OK && unmap(6, 4) == KERR_OK && regions() == 1 && vm.mmu.pages == 2);
    KTEST_CHECK(unmap(4, 2) == KERR_OK && unmap(4, 2) == KERR_NOENT && vm.mmu.pages == 0);
    finish();
}

static void test_both_ends(void) {
    start();
    KTEST_CHECK(map(0, 4, a, 0) == KERR_OK && map(4, 4, a, 4) == KERR_OK && map(8, 4, b, 0) == KERR_OK);
    KTEST_CHECK(map(2, 8, b, 8) == KERR_OK && regions() == 3); /* the middle one is gone */
    KTEST_CHECK(shows(1, a, 1) && shows(2, b, 8) && shows(9, b, 15) && shows(10, b, 2) && shows(11, b, 3));
    KTEST_CHECK(map(2, 8, b, 8) == KERR_OK && regions() == 3); /* the same again */
    finish();
}

/* An area that everybody else has given up stays until the GPU was told. */
static void test_held_until_told(void) {
    struct area *c;
    start();
    c = make_area(3);
    KTEST_CHECK(map(0, 3, c, 0) == KERR_OK && pvr_vm_is_stale(&vm));
    pvr_vm_let_go(&vm);
    KTEST_CHECK(!pvr_vm_is_stale(&vm) && area_delete(c) == KERR_OK && frames == 35);
    KTEST_CHECK(unmap(0, 3) == KERR_OK && pvr_vm_is_stale(&vm) && frames == 35 && tables > 1);
    pvr_vm_let_go(&vm);
    KTEST_CHECK(frames == 32 && tables == 1 && vm.gone == NULL);
    finish();
}

static void test_refusals(void) {
    start();
    KTEST_CHECK(pvr_vm_map(&vm, BASE + 1, PAGE, a, 0, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_vm_map(&vm, BASE, PAGE + 1, a, 0, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_vm_map(&vm, BASE, PAGE, a, 1, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_vm_map(&vm, BASE, 0, a, 0, 0) == KERR_INVAL);
    KTEST_CHECK(map(0, 17, a, 0) == KERR_INVAL && map(0, 1, a, 16) == KERR_INVAL && map(0, 2, a, 15) == KERR_INVAL);
    KTEST_CHECK(pvr_vm_map(&vm, BASE, 2 * PAGE, a, ~0ull - PAGE + 1, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_vm_map(&vm, PVR_MMU_SPACE - PAGE, 2 * PAGE, a, 0, 0) == KERR_INVAL);
    KTEST_CHECK(unmap(0, 0) == KERR_NOENT && regions() == 0);
    finish();
}

/* Short of memory at every step: all is as it was. */
static void test_no_memory(void) {
    start();
    KTEST_CHECK(map(0, 8, a, 0) == KERR_OK);
    for (int32_t i = 0; i < 8; i++) {
        uint32_t had = records;
        left = i;
        if (pvr_vm_map(&vm, 2 * PAGE + BASE, 4 * PAGE, b, 0, 0) != KERR_OK) {
            KTEST_CHECK(records == had && regions() == 1 && shows(2, a, 2) && shows(7, a, 7));
        } else {
            KTEST_CHECK(i >= 2);
            left = -1;
            KTEST_CHECK(map(0, 8, a, 0) == KERR_OK);
            pvr_vm_let_go(&vm);
        }
        left = -1;
    }
    /* Across a table's end, where new tables are needed too. */
    for (int32_t i = 0; i < 12; i++) {
        int rc;
        left = i;
        rc = map(510, 4, b, 0);
        left = -1;
        KTEST_CHECK(rc == KERR_OK ? shows(513, b, 3) && unmap(510, 4) == KERR_OK : shows(510, NULL, 0));
        pvr_vm_let_go(&vm);
        KTEST_CHECK(shows(0, a, 0) && tables == 1 + vm.mmu.tables && vm.mmu.tables == 2);
    }
    finish();
}

#define PAGES 1200u

static void test_against_a_list(void) {
    static struct {
        struct area *area;
        uint32_t page;
    } list[PAGES];
    uint32_t rng = 9;
    memset(list, 0, sizeof list);
    start();
    for (uint32_t round = 0; round < 6000; round++) {
        rng = rng * 1664525u + 1013904223u;
        uint32_t n = 1 + (rng >> 4) % 16, from = (rng >> 9) % (PAGES - 16), m = (rng >> 20) % (17 - n);
        struct area *area = (rng & 1) != 0 ? a : b;
        if ((rng >> 28) < 9) {
            KTEST_CHECK(map(from, n, area, m) == KERR_OK);
            for (uint32_t i = 0; i < n; i++) {
                list[from + i].area = area;
                list[from + i].page = m + i;
            }
        } else {
            const struct pvr_region *r = pvr_vm_region(&vm, BASE + from * PAGE);
            if (r != NULL) {
                uint32_t at = (uint32_t)((r->at - BASE) / PAGE), pages = (uint32_t)(r->bytes / PAGE);
                KTEST_CHECK(unmap(at, pages) == KERR_OK);
                memset(&list[at], 0, pages * sizeof list[0]);
            }
        }
        if (round % 50 == 0) {
            pvr_vm_let_go(&vm);
            (void)regions();
            for (uint32_t i = 0; i < PAGES; i++) {
                KTEST_CHECK(shows(i, list[i].area, list[i].page));
            }
        }
    }
    finish();
}

static void test_heaps(void) {
    static struct pvr_device core;
    const uint64_t base = pvr_heap(&core, 0).base, size = pvr_heap(&core, 0).size;
    KTEST_CHECK(pvr_heaps_contain(&core, base, size) && pvr_heaps_contain(&core, base + size - 1, 1));
    KTEST_CHECK(!pvr_heaps_contain(&core, base, size + 1) && !pvr_heaps_contain(&core, base - 1, 2));
    KTEST_CHECK(!pvr_heaps_contain(&core, base, 0) && !pvr_heaps_contain(&core, 0, 4096));
    KTEST_CHECK(!pvr_heaps_contain(&core, base, ~0ull) && !pvr_heaps_contain(&core, base + size, 1));
    KTEST_CHECK(pvr_heap(&core, 3).size == 0 && !pvr_heaps_contain(&core, pvr_heap(&core, 3).base, 4096));
    core.quirks.has_brn63142 = true;
    KTEST_CHECK(pvr_heaps_contain(&core, pvr_heap(&core, 3).base, 4096));
}

int main(void) {
    KTEST_RUN(test_cut_in_two);
    KTEST_RUN(test_both_ends);
    KTEST_RUN(test_held_until_told);
    KTEST_RUN(test_refusals);
    KTEST_RUN(test_no_memory);
    KTEST_RUN(test_against_a_list);
    KTEST_RUN(test_heaps);
    return ktest_failures();
}
