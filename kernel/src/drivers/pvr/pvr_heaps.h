/* pvr_heaps — the parts of the GPU's address space that programs may map, each
 * for its purpose (plan C7.3): Linux's table (pvr_vm.c there), which programs
 * read with DEV_QUERY. Pure. */
#ifndef MINIKERN_DRIVERS_PVR_HEAPS_H
#define MINIKERN_DRIVERS_PVR_HEAPS_H

#include <stdbool.h>
#include <stdint.h>

#include "pvr_device.h"

#define PVR_HEAPS 6u

struct pvr_heap {
    uint64_t base, size; /* size 0: this core has no such heap */
    uint32_t flags, page_size_log2;
};

struct pvr_heap pvr_heap(const struct pvr_device *core, uint32_t i);

/* Whether all of it lies in one heap. Not for no bytes, or ones that wrap. */
bool pvr_heaps_contain(const struct pvr_device *core, uint64_t at, uint64_t bytes);

#endif
