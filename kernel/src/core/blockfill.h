/* blockfill — bytes put on a block device by their offset, and ranges
 * zeroed: what something that lays a filesystem out needs, where a mounted
 * filesystem has the buffer cache. Offsets and lengths are whole blocks of
 * the device (KERR_INVAL otherwise); nothing is read. */
#ifndef MINIKERN_CORE_BLOCKFILL_H
#define MINIKERN_CORE_BLOCKFILL_H

#include "core/blockdev.h"

int blockfill_put(const struct blockdev *dev, uint64_t at, const void *buf, uint32_t len);

/* Zeroes `len` bytes from `at`, many blocks to a write. */
int blockfill_zero(const struct blockdev *dev, uint64_t at, uint64_t len);

#endif
