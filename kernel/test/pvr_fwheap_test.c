/* The firmware's heap (drivers/pvr/pvr_fwheap.h): Linux's order of objects must
 * come out at Linux's addresses, one of which the oracle has recorded. */
#include "drivers/pvr/pvr_fwheap.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"
#include "pvr_rogue_fwif.h"

static uint32_t table[PVR_FWHEAP_PAGES];
static struct pvr_fwheap h;

static uint32_t take(uint32_t bytes) {
    uint32_t page = ~0u;
    KTEST_CHECK(pvr_fwheap_take(&h, (bytes + 4095u) / 4096u, &page) == KERR_OK);
    return PVR_FWHEAP_BASE + page * 4096u;
}

static void start(void) {
    memset(table, 0, sizeof table);
    pvr_fwheap_init(&h, table);
}

/* As pvr_fw_init() does it, for firmware 1.1 of this core: every flush of the
 * GPU's page tables names the sync object at 0xc0022000
 * (refs/linux-oracle/regs/t2_buffer.log.xz). */
static void test_as_on_linux(void) {
    start();
    KTEST_CHECK(pvr_fwheap_take_at(&h, 0, 102400u / 4096u) == KERR_OK);     /* code */
    KTEST_CHECK(pvr_fwheap_take_at(&h, 0x32, 20480u / 4096u) == KERR_OK);   /* data */
    KTEST_CHECK(pvr_fwheap_take_at(&h, PVR_FWHEAP_CONNECTION_PAGE, 1) == KERR_OK);
    KTEST_CHECK(take(sizeof(struct rogue_fwif_ccb_ctl)) == 0xc0019000u);
    (void)take(PVR_KCCB_COMMANDS * sizeof(struct rogue_fwif_kccb_cmd));
    (void)take(sizeof(struct rogue_fwif_ccb_ctl));
    (void)take(PVR_FWCCB_COMMANDS * sizeof(struct rogue_fwif_fwccb_cmd));
    (void)take(PVR_KCCB_COMMANDS * sizeof(uint32_t)); /* answers */
    (void)take(sizeof(uint32_t));                                                /* power sync */
    (void)take(sizeof(struct rogue_fwif_hwrinfobuf));
    KTEST_CHECK(take(sizeof(uint32_t)) == 0xc0022000u);
}

static void test_best_fit(void) {
    uint32_t page;
    start();
    KTEST_CHECK(pvr_fwheap_take_at(&h, 10, 1) == KERR_OK); /* gaps of 10, 4, and the rest */
    KTEST_CHECK(pvr_fwheap_take_at(&h, 15, 1) == KERR_OK);
    KTEST_CHECK(take(3 * 4096) == PVR_FWHEAP_BASE + 11 * 4096);
    KTEST_CHECK(take(2 * 4096) == PVR_FWHEAP_BASE);
    KTEST_CHECK(take(4096) == PVR_FWHEAP_BASE + 14 * 4096);
    KTEST_CHECK(take(9 * 4096) == PVR_FWHEAP_BASE + 16 * 4096);
    KTEST_CHECK(pvr_fwheap_take(&h, PVR_FWHEAP_GENERAL_PAGES, &page) == KERR_NOMEM);
    KTEST_CHECK(pvr_fwheap_take(&h, 0, &page) == KERR_INVAL);
    KTEST_CHECK(pvr_fwheap_take_at(&h, 14, 1) == KERR_EXIST);
    KTEST_CHECK(pvr_fwheap_take_at(&h, PVR_FWHEAP_PAGES, 1) == KERR_INVAL);
    KTEST_CHECK(pvr_fwheap_take_at(&h, 1, ~0u) == KERR_INVAL);
}

/* The reserve and the fixed places are never given to who does not ask. */
static void test_the_end(void) {
    uint32_t page = 0, n = 0;
    start();
    while (pvr_fwheap_take(&h, 1, &page) == KERR_OK) {
        n++;
    }
    KTEST_CHECK(n == PVR_FWHEAP_GENERAL_PAGES && page == n - 1 && h.pages == n);
    KTEST_CHECK(PVR_FWHEAP_SYSINIT_PAGE == 0xff0 && PVR_FWHEAP_OSINIT_PAGE == 0xfe0);
    pvr_fwheap_give(&h, 0, PVR_FWHEAP_PAGES);
    KTEST_CHECK(h.pages == 0 && pvr_fwheap_take(&h, PVR_FWHEAP_GENERAL_PAGES, &page) == KERR_OK);
}

/* An entry as the processor reads it: the page number 6 bits up, uncached (2),
 * dirty (writable), valid, global. */
static void test_the_table(void) {
    start();
    (void)pvr_fwheap_take_at(&h, 7, 2);
    pvr_fwheap_enter(&h, 7, 0x1123f6000ull);
    pvr_fwheap_enter(&h, 8, 0xfffff000ull);
    KTEST_CHECK(table[7] == ((0x1123f6u << 6) | 0x17u) && table[8] == ((0xfffffu << 6) | 0x17u));
    pvr_fwheap_give(&h, 7, 1);
    KTEST_CHECK(table[7] == 0 && table[8] != 0 && h.pages == 1);
}

int main(void) {
    KTEST_RUN(test_as_on_linux);
    KTEST_RUN(test_best_fit);
    KTEST_RUN(test_the_end);
    KTEST_RUN(test_the_table);
    return ktest_failures();
}
