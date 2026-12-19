/* The GPU's page tables (drivers/pvr/pvr_mmu.h): the entries' bits, mapping
 * across tables, failures half way, what is stale, and a long random run
 * against a plain list of what is mapped. */
#include "drivers/pvr/pvr_mmu.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define MIB (1ull << 20)
#define GIB (1ull << 30)
#define FIRST_TABLE 0x123456000ull /* above 4 GiB, as the board's memory is */

static uint32_t tables, records, made;
static int32_t tables_left, records_left;

static int table(struct pvr_table_memory *out) {
    if (tables_left == 0) {
        return KERR_NOMEM;
    }
    tables_left--;
    tables++;
    out->cpu = aligned_alloc(4096, 4096);
    memset(out->cpu, 0, 4096);
    out->phys = FIRST_TABLE + 4096ull * made++;
    return KERR_OK;
}

static void untable(struct pvr_table_memory *t) {
    tables--;
    free(t->cpu);
}

static void *record(uint32_t bytes) {
    if (records_left == 0) {
        return NULL;
    }
    records_left--;
    records++;
    return calloc(1, bytes);
}

static void unrecord(void *p) {
    records--;
    free(p);
}

static const struct pvr_mmu_ports ports = {table, untable, record, unrecord};
static struct pvr_mmu m;
static struct pvr_mmu_walk w;

static void start(void) {
    tables = records = made = 0;
    tables_left = records_left = -1;
    KTEST_CHECK(pvr_mmu_init(&m, &ports) == KERR_OK);
}

static void finish(void) {
    pvr_mmu_fini(&m);
    KTEST_CHECK(tables == 0 && records == 0);
}

/* The words as the hardware reads them. */
static void test_the_entries(void) {
    start();
    KTEST_CHECK(pvr_mmu_root(&m) == FIRST_TABLE);
    KTEST_CHECK(pvr_mmu_map(&m, 5 * GIB + 3 * 2 * MIB + 7 * 4096, 0x2abcde000ull, 1, 0) == KERR_OK);
    KTEST_CHECK(pvr_mmu_walk(&m, 5 * GIB + 6 * MIB + 7 * 4096 + 0x123, &w) == KERR_OK);
    KTEST_CHECK(w.pc_index == 5 && w.pd_index == 3 && w.pt_index == 7);
    KTEST_CHECK(w.pc_entry == 0x1234571u); /* the directory's page number, 4 bits up, and valid */
    KTEST_CHECK(w.pd_entry == 0x123458001ull && w.pt_entry == 0x2abcde001ull);
    KTEST_CHECK(w.phys == 0x2abcde123ull && w.flags == 0);
    KTEST_CHECK(pvr_mmu_map(&m, 0, 0x1000, 1, PVR_PAGE_READ_ONLY) == KERR_OK);
    KTEST_CHECK(pvr_mmu_walk(&m, 0, &w) == KERR_OK && w.pt_entry == 0x1003u);
    KTEST_CHECK(pvr_mmu_map(&m, 4096, 0x1000, 1, PVR_PAGE_SLC_BYPASS) == KERR_OK);
    KTEST_CHECK(pvr_mmu_walk(&m, 4096, &w) == KERR_OK && w.pt_entry == 0x1009u);
    KTEST_CHECK(pvr_mmu_map(&m, 8192, 0x1000, 1, PVR_PAGE_PM_PROTECT) == KERR_OK);
    KTEST_CHECK(pvr_mmu_walk(&m, 8192, &w) == KERR_OK && w.pt_entry == 0x4000000000001001ull);
    KTEST_CHECK(w.flags == PVR_PAGE_PM_PROTECT);
    finish();
}

static void test_across_tables(void) {
    const uint64_t at = 2 * GIB - 4096, n = 1024 + 2; /* two directories, four tables */
    start();
    KTEST_CHECK(pvr_mmu_map(&m, at, 0x40000000ull, n, 0) == KERR_OK);
    KTEST_CHECK(m.pages == n && m.tables == 2 + 4);
    for (uint64_t i = 0; i < n; i++) {
        KTEST_CHECK(pvr_mmu_walk(&m, at + i * 4096, &w) == KERR_OK && w.phys == 0x40000000ull + i * 4096);
    }
    KTEST_CHECK(pvr_mmu_walk(&m, at - 4096, &w) == KERR_NOENT);
    KTEST_CHECK(pvr_mmu_walk(&m, at + n * 4096, &w) == KERR_NOENT);
    KTEST_CHECK(m.stale == (PVR_STALE_TABLE | PVR_STALE_DIRECTORY | PVR_STALE_CATALOGUE));
    m.stale = 0;
    KTEST_CHECK(pvr_mmu_unmap(&m, at + 4096, 1) == KERR_OK);
    KTEST_CHECK(m.stale == PVR_STALE_TABLE && m.pages == n - 1);
    KTEST_CHECK(pvr_mmu_unmap(&m, at + 4096, 1) == KERR_OK && m.pages == n - 1); /* again: nothing */
    KTEST_CHECK(pvr_mmu_unmap(&m, 0, PVR_MMU_SPACE / 4096) == KERR_OK);
    KTEST_CHECK(m.pages == 0 && m.tables == 0 && tables == 1 + 6); /* out of the tree, not freed */
    pvr_mmu_free_unused(&m);
    KTEST_CHECK(tables == 1);
    finish();
}

static void test_refusals(void) {
    start();
    KTEST_CHECK(pvr_mmu_map(&m, 1, 0, 1, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_map(&m, 0, 1, 1, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_map(&m, 0, 0, 0, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_map(&m, PVR_MMU_SPACE, 0, 1, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_map(&m, PVR_MMU_SPACE - 4096, 0, 2, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_map(&m, 4096, 0, ~0ull / 4096 + 1, 0) == KERR_INVAL); /* would wrap */
    KTEST_CHECK(pvr_mmu_map(&m, 0, PVR_MMU_SPACE - 4096, 2, 0) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_map(&m, PVR_MMU_SPACE - 4096, 0x1000, 1, 0) == KERR_OK);
    KTEST_CHECK(pvr_mmu_unmap(&m, PVR_MMU_SPACE - 4096, 2) == KERR_INVAL);
    KTEST_CHECK(pvr_mmu_walk(&m, PVR_MMU_SPACE, &w) == KERR_INVAL);
    KTEST_CHECK(m.pages == 1);
    finish();
}

/* A mapping takes the place of what it meets, each page counted once. */
static void test_an_overlap(void) {
    start();
    KTEST_CHECK(pvr_mmu_map(&m, 6 * MIB, 0x7000, 1, 0) == KERR_OK);
    KTEST_CHECK(pvr_mmu_map(&m, 0, 0x40000000ull, 3 * 512 + 1, 0) == KERR_OK);
    KTEST_CHECK(m.pages == 3 * 512 + 1 && m.tables == 5);
    KTEST_CHECK(pvr_mmu_walk(&m, 6 * MIB, &w) == KERR_OK && w.phys == 0x40000000ull + 6 * MIB);
    finish();
}

/* Tables made ahead, and given up again by unmapping. */
static void test_prepared(void) {
    start();
    KTEST_CHECK(pvr_mmu_prepare(&m, GIB - 4096, 2) == KERR_OK && m.tables == 4 && m.pages == 0);
    tables_left = 0;
    KTEST_CHECK(pvr_mmu_map(&m, GIB, 0x5000, 1, 0) == KERR_OK);
    KTEST_CHECK(pvr_mmu_unmap(&m, GIB - 4096, 2) == KERR_OK && m.tables == 0);
    KTEST_CHECK(pvr_mmu_prepare(&m, 0, 0) == KERR_INVAL && pvr_mmu_prepare(&m, 1, 1) == KERR_INVAL);
    finish();
}

/* Out of memory at each step of a mapping that needs six tables. */
static void test_no_memory(void) {
    for (int32_t i = 0; i < 12; i++) {
        start();
        tables_left = i % 2 == 0 ? i / 2 : -1;
        records_left = i % 2 == 0 ? -1 : i / 2;
        KTEST_CHECK(pvr_mmu_map(&m, 2 * GIB - 4096, 0, 1026, 0) == KERR_NOMEM);
        KTEST_CHECK(m.pages == 0 && m.tables == 0);
        tables_left = records_left = -1;
        KTEST_CHECK(pvr_mmu_map(&m, 2 * GIB, 0x9000, 1, 0) == KERR_OK); /* what is there outlives a failure */
        tables_left = records_left = 0;
        KTEST_CHECK(pvr_mmu_map(&m, 2 * GIB - 4096, 0, 1026, 0) == KERR_NOMEM && m.pages == 1 && m.tables == 2);
        KTEST_CHECK(pvr_mmu_walk(&m, 2 * GIB, &w) == KERR_OK && w.phys == 0x9000);
        tables_left = records_left = -1;
        KTEST_CHECK(pvr_mmu_map(&m, 2 * GIB - 4096, 0, 1026, 0) == KERR_OK);
        finish();
    }
    tables_left = 0;
    records_left = -1;
    KTEST_CHECK(pvr_mmu_init(&m, &ports) == KERR_NOMEM && records == 0);
}

static void test_damage_is_seen(void) {
    start();
    (void)pvr_mmu_map(&m, GIB, 0x5000, 1, 0);
    KTEST_CHECK(pvr_mmu_walk(&m, GIB, &w) == KERR_OK);
    /* The catalogue is the first table that was made. */
    struct pvr_table_memory *root = (struct pvr_table_memory *)m.root; /* its first member */
    ((uint32_t *)root->cpu)[1] ^= 0x10u;
    KTEST_CHECK(pvr_mmu_walk(&m, GIB, &w) == KERR_FAULT);
    ((uint32_t *)root->cpu)[1] = 0;
    KTEST_CHECK(pvr_mmu_walk(&m, GIB, &w) == KERR_NOENT);
    finish();
}

/* 64 MiB over the edge of two GiB, page by page in a list, and the tables
 * must say the same. */
#define PAGES 16384u
#define BASE (3 * GIB - 32 * MIB)

static void test_against_a_list(void) {
    static uint64_t list[PAGES]; /* the physical page, 0 for none */
    uint32_t rng = 1, mapped = 0;
    memset(list, 0, sizeof list);
    start();
    for (uint32_t round = 0; round < 4000; round++) {
        rng = rng * 1664525u + 1013904223u;
        uint32_t from = (rng >> 8) % PAGES, n = 1u + (rng >> 4) % 900u;
        n = from + n > PAGES ? PAGES - from : n;
        bool put = (rng & 0x80000000u) != 0;
        uint64_t phys = 0x40000000ull + 4096ull * ((rng >> 3) % 100000u);
        if (put) {
            KTEST_CHECK(pvr_mmu_map(&m, BASE + from * 4096ull, phys, n, 0) == KERR_OK);
        } else {
            KTEST_CHECK(pvr_mmu_unmap(&m, BASE + from * 4096ull, n) == KERR_OK);
        }
        for (uint32_t i = from; i < from + n; i++) {
            mapped += put && list[i] == 0 ? 1u : 0u;
            mapped -= !put && list[i] != 0 ? 1u : 0u;
            list[i] = put ? phys + (i - from) * 4096ull : 0;
        }
        KTEST_CHECK(m.pages == mapped);
        if (round % 64 == 0) {
            pvr_mmu_free_unused(&m);
            KTEST_CHECK(tables == 1 + m.tables);
            for (uint32_t i = 0; i < PAGES; i++) {
                int rc = pvr_mmu_walk(&m, BASE + i * 4096ull, &w);
                KTEST_CHECK(rc == (list[i] == 0 ? KERR_NOENT : KERR_OK) && w.phys == list[i]);
            }
        }
    }
    finish();
}

int main(void) {
    KTEST_RUN(test_the_entries);
    KTEST_RUN(test_across_tables);
    KTEST_RUN(test_refusals);
    KTEST_RUN(test_an_overlap);
    KTEST_RUN(test_prepared);
    KTEST_RUN(test_no_memory);
    KTEST_RUN(test_damage_is_seen);
    KTEST_RUN(test_against_a_list);
    return ktest_failures();
}
