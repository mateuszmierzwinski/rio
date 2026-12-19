/* The rings between the kernel and the GPU's firmware (drivers/pvr/pvr_ccb.h),
 * with the firmware's side played here. */
#include "drivers/pvr/pvr_ccb.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define COUNT 8u
#define WORDS 3u

static struct rogue_fwif_ccb_ctl ctl;
static uint32_t memory[COUNT * WORDS + 4];
static struct pvr_ccb r;

static void start(void) {
    memset(memory, 0x77, sizeof memory);
    pvr_ccb_init(&r, &ctl, memory, COUNT, WORDS * 4);
}

static int put(uint32_t n) {
    const uint32_t c[WORDS] = {n, n + 1, n + 2};
    return pvr_ccb_put(&r, c);
}

static void test_full_and_empty(void) {
    uint32_t c[WORDS];
    start();
    KTEST_CHECK(ctl.wrap_mask == COUNT - 1 && ctl.cmd_size == 12 && !pvr_ccb_take(&r, c));
    for (uint32_t i = 0; i < COUNT - 1; i++) {
        KTEST_CHECK(pvr_ccb_next(&r) == i && put(i * 10) == KERR_OK && pvr_ccb_waiting(&r) == i + 1);
    }
    KTEST_CHECK(pvr_ccb_full(&r) && put(99) == KERR_BUSY && ctl.write_offset == COUNT - 1);
    KTEST_CHECK(pvr_ccb_take(&r, c) && c[0] == 0 && c[2] == 2 && put(70) == KERR_OK && ctl.write_offset == 0);
    KTEST_CHECK(memory[COUNT * WORDS] == 0x77777777u);
}

/* 1000 commands through it, in order, taken in gulps of every size. */
static void test_order(void) {
    uint32_t c[WORDS], in = 0, out = 0;
    start();
    while (out < 1000) {
        while (in < 1000 && in - out < 1 + in % (COUNT - 1)) {
            KTEST_CHECK(put(in) == KERR_OK);
            in++;
        }
        KTEST_CHECK(pvr_ccb_waiting(&r) == in - out);
        KTEST_CHECK(pvr_ccb_take(&r, c) && c[0] == out && c[1] == out + 1 && c[2] == out + 2);
        out++;
    }
}

/* Offsets that the firmware made up stay in the ring. */
static void test_wild_offsets(void) {
    uint32_t c[WORDS];
    start();
    ctl.read_offset = 0xfffffff3u;
    KTEST_CHECK(pvr_ccb_waiting(&r) == (0u - 3u) % COUNT && put(1) == KERR_OK);
    ctl.write_offset = 0x80000007u;
    KTEST_CHECK(pvr_ccb_next(&r) == 7 && pvr_ccb_take(&r, c) && ctl.read_offset < COUNT);
    ctl.wrap_mask = ~0u; /* its copy of the size is not asked */
    KTEST_CHECK(put(5) == KERR_OK && ctl.write_offset == 0 && memory[COUNT * WORDS] == 0x77777777u);
}

int main(void) {
    KTEST_RUN(test_full_and_empty);
    KTEST_RUN(test_order);
    KTEST_RUN(test_wild_offsets);
    return ktest_failures();
}
