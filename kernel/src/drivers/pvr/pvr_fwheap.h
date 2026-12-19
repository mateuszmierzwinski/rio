/* pvr_fwheap — the 16 MiB that the GPU's firmware sees, and the page table of
 * its MIPS processor (plan C3.2). Where each object lies follows Linux 7.3.9
 * (drm_mm's best fit, pvr_vm_mips.c), so that the two kernels' structures can
 * be compared address by address. Pure: the table's memory is the caller's. */
#ifndef MINIKERN_DRIVERS_PVR_FWHEAP_H
#define MINIKERN_DRIVERS_PVR_FWHEAP_H

#include <stdint.h>

#include "core/types.h"

#define PVR_FWHEAP_BASE 0xc0000000u /* as the firmware sees it */
#define PVR_FWHEAP_PAGES 4096u
#define PVR_FWHEAP_TABLE_BYTES (PVR_FWHEAP_PAGES * 4u)

/* How many commands the rings to and from the firmware hold, as in Linux
 * (pvr_fw.h there; not in the interface's headers). */
#define PVR_KCCB_COMMANDS 128u
#define PVR_FWCCB_COMMANDS 32u

/* Its end: three places of 64 KiB for what the firmware looks for at fixed
 * addresses. Below them 1 MiB that Linux keeps free. */
#define PVR_FWHEAP_CONFIG_PAGE (PVR_FWHEAP_PAGES - 48u)
#define PVR_FWHEAP_CONNECTION_PAGE PVR_FWHEAP_CONFIG_PAGE
#define PVR_FWHEAP_OSINIT_PAGE (PVR_FWHEAP_CONFIG_PAGE + 16u)
#define PVR_FWHEAP_SYSINIT_PAGE (PVR_FWHEAP_CONFIG_PAGE + 32u)
#define PVR_FWHEAP_GENERAL_PAGES (PVR_FWHEAP_CONFIG_PAGE - 256u)

struct pvr_fwheap {
    volatile uint32_t *table; /* PVR_FWHEAP_PAGES entries */
    uint64_t taken[PVR_FWHEAP_PAGES / 64u];
    uint32_t pages; /* taken */
};

void pvr_fwheap_init(struct pvr_fwheap *h, volatile uint32_t *table);

/* Room for `pages` pages in the smallest gap that has it, at its start.
 * KERR_NOMEM without one. */
int pvr_fwheap_take(struct pvr_fwheap *h, uint32_t pages, uint32_t *page);

/* Exactly there. KERR_EXIST when any of it is taken, KERR_INVAL past the end. */
int pvr_fwheap_take_at(struct pvr_fwheap *h, uint32_t page, uint32_t pages);

/* Enters a taken page: readable, writable, and past the processor's cache, as
 * Linux maps all of its firmware's memory. */
void pvr_fwheap_enter(struct pvr_fwheap *h, uint32_t page, phys_t phys);

/* Gives the pages back, and takes them out of the table. */
void pvr_fwheap_give(struct pvr_fwheap *h, uint32_t page, uint32_t pages);

#endif
