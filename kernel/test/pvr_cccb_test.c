/* A queue's ring (drivers/pvr/pvr_cccb.h), with the firmware played here: it
 * must find every command whole and in order, and paddings where they belong. */
#include "drivers/pvr/pvr_cccb.h"

#include <string.h>

#include "ktest.h"

#define BYTES 4096u
#define HEADER ((uint32_t)sizeof(struct rogue_fwif_ccb_cmd_header))

static struct rogue_fwif_cccb_ctl ctl;
static _Alignas(8) uint8_t ring[BYTES + 64];
static struct pvr_cccb r;
static uint32_t paddings;

static void start(void) {
    memset(ring, 0xcc, sizeof ring);
    pvr_cccb_init(&r, &ctl, ring, BYTES);
    paddings = 0;
}

/* The firmware's side: the next command's type and data, or 0. */
static uint32_t take(uint8_t *data, uint32_t *bytes) {
    struct rogue_fwif_ccb_cmd_header h;
    while (ctl.read_offset != r.write) {
        uint32_t at = ctl.read_offset;
        memcpy(&h, ring + at, HEADER);
        KTEST_CHECK(at + HEADER + h.cmd_size <= BYTES && h.cmd_size % 8 == 0);
        ctl.read_offset = (at + HEADER + h.cmd_size) & (BYTES - 1);
        if (h.cmd_type == ROGUE_FWIF_CCB_CMD_TYPE_PADDING) {
            paddings++;
            continue;
        }
        KTEST_CHECK(h.ext_job_ref == h.int_job_ref);
        memcpy(data, ring + at + HEADER, h.cmd_size);
        *bytes = h.cmd_size;
        return h.cmd_type;
    }
    return 0;
}

static void test_sizes(void) {
    start();
    KTEST_CHECK(ctl.wrap_mask == BYTES - 1 && pvr_cccb_command(0) == HEADER && pvr_cccb_command(9) == HEADER + 16);
    KTEST_CHECK(pvr_cccb_can_fit(&r, BYTES / 2 - HEADER) && !pvr_cccb_can_fit(&r, BYTES / 2 - HEADER + 8));
    KTEST_CHECK(!pvr_cccb_can_fit(&r, ~0u) && pvr_cccb_fits(&r, BYTES / 2));
}

/* 20,000 commands of every size through it, taken in bursts. What fits by its
 * own word is written; what never fits by it must one day. */
static void test_a_long_run(void) {
    uint8_t data[2048], got[2048];
    uint32_t rng = 5, in = 0, out = 0, bytes = 0, refused = 0;
    static uint32_t sizes[20000];
    start();
    while (out < 20000) {
        rng = rng * 1664525u + 1013904223u;
        uint32_t size = 1 + (rng >> 8) % 1200;
        if (in < 20000 && pvr_cccb_fits(&r, pvr_cccb_command(size))) {
            memset(data, (int)(in & 0xff), size);
            sizes[in] = size;
            pvr_cccb_put(&r, 0x100 + in, data, size, in);
            in++;
        } else {
            refused++;
            for (uint32_t n = 1 + (rng >> 4) % 5; n > 0 && out < in; n--) {
                KTEST_CHECK(take(got, &bytes) == 0x100 + out && bytes == ((sizes[out] + 7) & ~7u));
                for (uint32_t i = 0; i < bytes; i++) {
                    KTEST_CHECK(got[i] == (i < sizes[out] ? (out & 0xff) : 0));
                }
                out++;
            }
        }
    }
    KTEST_CHECK(refused > 1000 && paddings > 1000 && take(got, &bytes) == 0);
    for (uint32_t i = BYTES; i < sizeof ring; i++) {
        KTEST_CHECK(ring[i] == 0xcc);
    }
}

/* A sequence that can fit does, once the ring is empty, from any place. */
static void test_from_any_place(void) {
    uint8_t d[2048] = {0}, got[2048];
    uint32_t bytes;
    for (uint32_t at = 0; at < BYTES; at += 8) {
        start();
        r.write = ctl.read_offset = at;
        if (at + HEADER > BYTES) {
            continue; /* the ring never ends there */
        }
        KTEST_CHECK(pvr_cccb_fits(&r, BYTES / 2 - HEADER));
        pvr_cccb_put(&r, 7, d, 1024, 1);
        KTEST_CHECK(take(got, &bytes) == 7 && take(got, &bytes) == 0);
    }
    r.ctl->read_offset = 0xffffff00u; /* what the firmware made up stays in the ring */
    KTEST_CHECK(pvr_cccb_fits(&r, 8) || !pvr_cccb_fits(&r, BYTES));
}

int main(void) {
    KTEST_RUN(test_sizes);
    KTEST_RUN(test_a_long_run);
    KTEST_RUN(test_from_any_place);
    return ktest_failures();
}
