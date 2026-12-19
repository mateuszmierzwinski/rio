/* drmdev — the GPU's device nodes and the requests every DRM device has (plan
 * C6.1, C6.2): /dev/dri/card0 (226:0) and /dev/dri/renderD128 (226:128), as
 * libdrm looks for them, and what it reads of them in /sys (B4.2).
 *
 * Every open of either is a client of its own, which holds its sync objects
 * and, with the driver, its buffers and contexts. There is one GPU, so one of
 * each node.
 *
 * Requests answer as Linux 7.3.9's do (refs/linux-oracle). Where this kernel
 * has less, it says so instead: passing buffers between processes (PRIME) is
 * not there, so its capability is 0, where Linux reports 3. */
#ifndef MINIKERN_KERNEL_DRMDEV_H
#define MINIKERN_KERNEL_DRMDEV_H

#include <stdbool.h>
#include <stdint.h>

#include "core/handles.h"

#define DRM_BUFFER_SLOT_BITS 12u  /* 4096 buffers a client */
#define DRM_VM_SLOT_BITS 6u       /* 64 address spaces a client; Mesa makes one a device */
#define DRM_CONTEXT_SLOT_BITS 8u  /* 256 contexts a client */
#define DRM_FREELIST_SLOT_BITS 8u
#define DRM_TARGET_SLOT_BITS 10u
#define DRM_SYNCOBJ_SLOT_BITS 10u /* 1024 sync objects a client; Mesa's triangle uses 6 at once */

/* One open. */
struct drm_client {
    uint32_t id;  /* from 1, never used again: what traces and the debugger show */
    bool primary; /* card0 */
    struct handles syncobjs;
    void *syncobj_slots[1u << DRM_SYNCOBJ_SLOT_BITS];
    uint32_t syncobj_generations[1u << DRM_SYNCOBJ_SLOT_BITS];
    struct handles buffers; /* kernel/pvr_bo.h */
    void *buffer_slots[1u << DRM_BUFFER_SLOT_BITS];
    uint32_t buffer_generations[1u << DRM_BUFFER_SLOT_BITS];
    struct handles vms; /* kernel/pvr_vmctx.h */
    void *vm_slots[1u << DRM_VM_SLOT_BITS];
    uint32_t vm_generations[1u << DRM_VM_SLOT_BITS];
    struct handles contexts; /* kernel/pvr_ctx.h */
    void *context_slots[1u << DRM_CONTEXT_SLOT_BITS];
    uint32_t context_generations[1u << DRM_CONTEXT_SLOT_BITS];
    struct handles freelists; /* kernel/pvr_freelist.h */
    void *freelist_slots[1u << DRM_FREELIST_SLOT_BITS];
    uint32_t freelist_generations[1u << DRM_FREELIST_SLOT_BITS];
    struct handles targets; /* kernel/pvr_target.h */
    void *target_slots[1u << DRM_TARGET_SLOT_BITS];
    uint32_t target_generations[1u << DRM_TARGET_SLOT_BITS];
    struct drm_client *next;
};

/* A request: `data` is the program's structure, already here, and goes back
 * to it as `fn` leaves it. */
struct drm_request {
    uint32_t code; /* Linux's number, size and direction */
    bool render;   /* allowed on the render node */
    int32_t (*fn)(struct drm_client *c, void *data);
};

#define DRM_IOWR(nr, type) (0xc0000000u | (uint32_t)sizeof(type) << 16 | 0x6400u | (nr))
#define DRM_IOW(nr, type) (0x40000000u | (uint32_t)sizeof(type) << 16 | 0x6400u | (nr))

int drmdev_install(void);

/* How many are open now, and the first of them. */
uint32_t drmdev_clients(void);
struct drm_client *drmdev_first_client(void);

#endif
