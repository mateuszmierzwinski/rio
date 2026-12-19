/* pvr_vm — what is mapped in one address space of the GPU (plan C7.3): which
 * part of which area lies where, over the page tables (pvr_mmu.h). Pure.
 *
 * As Linux has it: a new mapping takes the place of what it meets, which may
 * leave one or two pieces of an old one; and a mapping, or a piece, is
 * unmapped whole or not at all.
 *
 * **What goes is kept until `pvr_vm_let_go`**: the GPU may still use it until
 * it was told to forget its tables. Callers lock a space against each other. */
#ifndef MINIKERN_DRIVERS_PVR_VM_H
#define MINIKERN_DRIVERS_PVR_VM_H

#include <stdbool.h>
#include <stdint.h>

#include "core/area.h"
#include "drivers/pvr/pvr_mmu.h"

struct pvr_region {
    uint64_t at, bytes;
    struct area *area; /* held */
    uint64_t offset;   /* in the area */
    uint32_t flags;    /* PVR_PAGE_* */
    struct pvr_region *next;
};

struct pvr_vm {
    struct pvr_mmu mmu;
    struct pvr_region *regions; /* by address */
    struct pvr_region *gone;
};

int pvr_vm_init(struct pvr_vm *vm, const struct pvr_mmu_ports *ports);

/* Everything, at once. The GPU must have let go of the space. */
void pvr_vm_fini(struct pvr_vm *vm);

/* Maps `bytes` of the area from `offset` on, at `at`. KERR_INVAL for what is no
 * whole pages, or past the area or the space; KERR_NOMEM. After an error all
 * is as it was. */
int pvr_vm_map(struct pvr_vm *vm, uint64_t at, uint64_t bytes, struct area *area, uint64_t offset,
               uint32_t flags);

/* KERR_NOENT unless exactly this is one region. */
int pvr_vm_unmap(struct pvr_vm *vm, uint64_t at, uint64_t bytes);

/* Whether the GPU has to be told to forget its tables. */
bool pvr_vm_is_stale(const struct pvr_vm *vm);

/* It was told: gives back what is gone. */
void pvr_vm_let_go(struct pvr_vm *vm);

/* The region that `at` is in, or NULL; and the last one that ends at or before
 * it, or NULL. */
const struct pvr_region *pvr_vm_region(const struct pvr_vm *vm, uint64_t at);
const struct pvr_region *pvr_vm_region_below(const struct pvr_vm *vm, uint64_t at);

#endif
