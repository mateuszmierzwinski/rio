/* abiput — a Linux structure's fields written at their offsets.
 *
 * **At fixed offsets rather than through a C struct**: this compiler's idea
 * of the padding has differed from the ABI's here before (`epoll_event`),
 * and an offset in one place cannot drift from a declaration somewhere else. */
#ifndef MINIKERN_KERNEL_ABIPUT_H
#define MINIKERN_KERNEL_ABIPUT_H

#include <stdint.h>

static inline void put_stat_u32(uint8_t *at, uint32_t off, uint32_t v) {
    for (uint32_t i = 0; i < 4u; i++) {
        at[off + i] = (uint8_t)(v >> (i * 8u));
    }
}

static inline void put_stat_u64(uint8_t *at, uint32_t off, uint64_t v) {
    for (uint32_t i = 0; i < 8u; i++) {
        at[off + i] = (uint8_t)(v >> (i * 8u));
    }
}

#endif
