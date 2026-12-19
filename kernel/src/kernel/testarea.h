/* testarea — areas made on request, for the tests (plan K2), part of
 * /dev/rio-test. A program makes them, maps them at offset id << 30, and asks
 * the kernel or "the device" to read and write them; the device goes past the
 * caches, as the GPU does, where the machine has that way. */
#ifndef MINIKERN_KERNEL_TESTAREA_H
#define MINIKERN_KERNEL_TESTAREA_H

#include <stdint.h>

#include "core/fdt.h"
#include "core/types.h"

struct area;

#define TESTAREA_MAKE 0xc0185207u /* `_IOWR('R', 7, struct testarea_make)` */
#define TESTAREA_DO 0xc0205208u   /* `_IOWR('R', 8, struct testarea_do)` */

struct testarea_make {
    uint64_t bytes;
    uint32_t lock, cache; /* enum area_lock, enum area_cache */
    uint32_t id;          /* out */
    uint32_t real;        /* out: 1 when uncached memory and the device's way are there */
};

enum testarea_op {
    TESTAREA_DELETE,
    TESTAREA_HOLD, /* as a device at work does */
    TESTAREA_LET_GO,
    TESTAREA_KERNEL_READ, /* the 8 bytes at offset, through the kernel's mapping */
    TESTAREA_KERNEL_WRITE,
    TESTAREA_DEVICE_READ, /* past the caches */
    TESTAREA_DEVICE_WRITE,
    TESTAREA_FOR_DEVICE, /* the two syncs; value is how many bytes */
    TESTAREA_FOR_CPU,
    TESTAREA_RUNS, /* value: in how many pieces it lies */
    /* The DMA controller copies the page at offset to the same page of area
     * `value`, by the addresses a device is given. ENOENT where there is no
     * controller. (It cannot reach the alias: such a copy never ends.) */
    TESTAREA_DMA,
    /* A driver's memory (kernel/dmamem.h) of `value` bytes, for a device that
     * does not look in the caches; offset 1: in one run. `id` is out, the
     * area's. There is one at a time; the next call, or one of 0 bytes, gives
     * it back. */
    TESTAREA_DRIVER_MEMORY,
};

struct testarea_do {
    uint32_t id, op;
    uint64_t offset;
    uint64_t value; /* in and out */
    uint64_t pad;
};

int32_t testarea_ioctl(uint32_t request, virt_t arg);
/* The tree to find the DMA controller in, for the copy. It is switched
 * on by the first one and not at boot: a block nobody has tried must not
 * be able to keep the board from starting. */
void testarea_set_tree(const struct fdt *fdt);

struct area *testarea_at(uint64_t offset, uint64_t *inside);

#endif
