/* pvr_vmctx — the GPU's address spaces for programs (plan C7.3): the requests
 * CREATE_VM_CONTEXT, DESTROY_VM_CONTEXT, VM_MAP and VM_UNMAP, with the answers
 * and refusals of Linux 7.3.9 (pvr_drv.c, pvr_vm.c: GPL-2.0-only OR MIT; read
 * for what they do).
 *
 * A space lives as long as anybody holds it: its client by a handle, later a
 * context whose jobs run in it. What it maps holds its area, until the GPU was
 * told to forget it. */
#ifndef MINIKERN_KERNEL_PVR_VMCTX_H
#define MINIKERN_KERNEL_PVR_VMCTX_H

#include <stdbool.h>
#include <stdint.h>

#include "drivers/pvr/pvr_fw.h"
#include "drivers/pvr/pvr_vm.h"
#include "kernel/drmdev.h"

struct pvr_vmctx {
    uint32_t id; /* from 1, never used again: the debugger's */
    uint32_t refs;
    bool locked; /* somebody changes the mappings, and may sleep */
    struct pvr_vm vm;
    struct pvr_fw_object firmware; /* what it knows of the space */
    struct pvr_vmctx *next;
};

const struct drm_request *pvr_vmctx_request(uint32_t nr);

/* The client's space of that handle, held; NULL for none. */
struct pvr_vmctx *pvr_vmctx_get(const struct drm_client *c, uint32_t handle);
void pvr_vmctx_put(struct pvr_vmctx *v); /* the last one may sleep */

void pvr_vmctx_drop_all(struct drm_client *c);

/* Takes every mapping away, for the program is gone: what the GPU still does
 * there ends at its next step. May sleep. */
void pvr_vmctx_unmap_all(struct pvr_vmctx *v);

/* Says in the log what the GPU found at an address where it faulted: how far
 * the page tables lead, and the mapping before it. */
void pvr_vmctx_say_fault(const struct pvr_vmctx *v, uint64_t at);

/* The same in one line of text, for a record that outlives the log: the
 * address, and where it lies against the space's mappings. How many bytes
 * were written. */
uint32_t pvr_vmctx_fault_text(const struct pvr_vmctx *v, uint64_t at, char *out, uint32_t room);

/* The debugger's `pvr_mmu`: the spaces, or one address walked as the GPU
 * walks it. */
void pvr_vmctx_install_commands(void);

#endif
