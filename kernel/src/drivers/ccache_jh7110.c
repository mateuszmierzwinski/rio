#include "drivers/ccache_jh7110.h"

#include <stddef.h>

#include "arch/riscv/cache.h"
#include "arch/riscv/mmu.h"
#include "core/errno.h"

#define CCACHE_COMPATIBLE "sifive,ccache0"
#define FLUSH64 0x200u

static volatile uint64_t *flush64;

int ccache_init(const struct fdt *fdt) {
    char path[64];
    phys_t base = 0;
    uint64_t size = 0;
    uint8_t *at;
    if (fdt_find_compatible(fdt, CCACHE_COMPATIBLE, path, sizeof path) != KERR_OK ||
        fdt_device_reg(fdt, path, 0, &base, &size) != KERR_OK || size <= FLUSH64) {
        return KERR_NOENT;
    }
    at = mmu_map_device(base, size);
    if (at == NULL) {
        return KERR_NOMEM;
    }
    flush64 = (volatile uint64_t *)(at + FLUSH64);
    return KERR_OK;
}

/* All of this hart's stores reach the cache before the flushes are issued,
 * and the flushes complete before anything that follows. */
static inline void full_fence(void) {
    __asm__ volatile("fence rw, rw" ::: "memory");
}

/* **One hart flushes at a time.** The controller has one register a line's
 * address is written to, and a write that comes while another hart's flush
 * of a line is under way is lost: that line stays in the cache, and a device
 * reading memory sees what was there before. The kernel lock used to keep
 * the harts apart here without anybody having meant it to; the day the
 * areas' flush was made with that lock let go (2026-12-29) a camera's
 * picture in a window came out with cache-line-long dashes of the picture
 * before, and so did films. A lock of the controller's own, held for a few
 * lines at a time so that a long flush does not keep a short one waiting. */
#define LINES_A_TURN 32u
static uint32_t flushing; /* 1 while a hart is at the register */

static void take_the_register(void) {
    uint32_t free = 0;
    while (!__atomic_compare_exchange_n(&flushing, &free, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        free = 0;
    }
}

static void give_the_register(void) {
    full_fence(); /* the last line's flush is done before the next hart's first */
    __atomic_store_n(&flushing, 0u, __ATOMIC_RELEASE);
}

int ccache_flush_range(phys_t base, uint64_t bytes) {
    phys_t line = base & ~(phys_t)(CACHE_LINE_BYTES - 1u);
    if (flush64 == NULL) {
        return KERR_NODEV;
    }
    full_fence();
    while (line < base + bytes) {
        take_the_register();
        for (uint32_t n = 0; n < LINES_A_TURN && line < base + bytes; n++, line += CACHE_LINE_BYTES) {
            *flush64 = line;
        }
        give_the_register();
    }
    full_fence();
    return KERR_OK;
}
