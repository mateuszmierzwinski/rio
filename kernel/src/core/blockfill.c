#include "core/blockfill.h"

#include <stddef.h>

#include "core/errno.h"

/* How much one zeroing write carries: 64 KiB, which a USB stick takes in
 * sixteen commands and an NVMe drive in one. */
#define ZERO_RUN 65536u

static bool whole_blocks(const struct blockdev *dev, uint64_t at, uint64_t len) {
    return dev->write != NULL && !dev->read_only && len != 0 && at % dev->block_size == 0 &&
           len % dev->block_size == 0;
}

int blockfill_put(const struct blockdev *dev, uint64_t at, const void *buf, uint32_t len) {
    if (!whole_blocks(dev, at, len)) {
        return KERR_INVAL;
    }
    return dev->write(dev->self, at / dev->block_size, len / dev->block_size, buf);
}

int blockfill_zero(const struct blockdev *dev, uint64_t at, uint64_t len) {
    static const uint8_t zeroes[ZERO_RUN];
    int rc = whole_blocks(dev, at, len) && dev->block_size <= ZERO_RUN ? KERR_OK : KERR_INVAL;
    while (rc == KERR_OK && len != 0) {
        uint32_t run = len < ZERO_RUN ? (uint32_t)len : ZERO_RUN;
        rc = blockfill_put(dev, at, zeroes, run);
        at += run;
        len -= run;
    }
    return rc;
}
