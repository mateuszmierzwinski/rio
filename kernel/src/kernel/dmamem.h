/* dmamem — memory a driver shares with its device (plan C0.2), on areas
 * (core/area.h): one call gives a named area, the kernel's view of it and the
 * addresses the device is given. It shows in the debugger's `areas` and in
 * /proc/meminfo like any other. */
#ifndef MINIKERN_KERNEL_DMAMEM_H
#define MINIKERN_KERNEL_DMAMEM_H

#include <stdbool.h>
#include <stdint.h>

#include "core/area.h"
#include "core/types.h"

struct dma_request {
    const char *name; /* the area's */
    uint64_t bytes;   /* rounded up to pages */
    bool one_run;     /* the device takes a single address for all of it */
    /* The device looks in the CPU's caches (NVMe, GMAC, the DMA controller):
     * ordinary memory. The GPU and the display do not, and get memory past the
     * caches: for them neither side ever needs a sync, only `dma_publish`. */
    bool snoops;
};

struct dma_mem {
    struct area *area; /* NULL: none */
    void *cpu;         /* all of it in a row, zeroed */
    uint64_t bytes;    /* whole pages */
};

/* KERR_INVAL for a request that makes no sense, KERR_NOMEM, KERR_NOSPC, with
 * nothing kept. Lets go of the kernel lock for moments, as area_create does. */
int dma_alloc(const struct dma_request *want, struct dma_mem *out);

/* Gives it back; nothing for memory that was never had, or given back
 * before. The device must be done with it: what may still write to it holds
 * the area itself (`area_get`). */
void dma_free(struct dma_mem *m);

/* Where the device finds that byte, 0 past the end. The page it is in lies
 * together; of memory in one run, all of it does. */
phys_t dma_address(const struct dma_mem *m, uint64_t offset);

/* Everything written so far is there before anything written after it: before
 * telling a device to look. */
static inline void dma_publish(void) {
    __asm__ volatile("fence iorw, iorw" : : : "memory");
}

#endif
