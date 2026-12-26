/* pvr_bo — the GPU's buffer objects (plan C7.1, C7.2): DRM's GEM_CLOSE, and
 * the powervr driver's CREATE_BO and GET_BO_MMAP_OFFSET, with the flags and
 * refusals of Linux 7.3.9 (pvr_drv.c, pvr_gem.c, pvr_drm.h: GPL-2.0-only OR
 * MIT; read for what they do, nothing taken over).
 *
 * A buffer is an area (core/area.h): all frames there from the start, zeroed,
 * and past the caches, since the GPU does not see them and Mesa never says
 * when it has written. A client names it by a handle; mappings, and later the
 * GPU's, hold the area themselves and outlive the handle. */
#ifndef MINIKERN_KERNEL_PVR_BO_H
#define MINIKERN_KERNEL_PVR_BO_H

#include <stdint.h>

#include "core/area.h"
#include "kernel/drmdev.h"

#define PVR_BO_BYPASS_DEVICE_CACHE 1u
#define PVR_BO_PM_FW_PROTECT 2u /* for the GPU's parameter manager and firmware only */
#define PVR_BO_ALLOW_CPU_USERSPACE_ACCESS 4u

struct pvr_bo {
    uint32_t refs; /* handles of any client, and shared descriptors (kernel/pvr_prime.h) */
    struct area *area;
    uint64_t flags;
};

void pvr_bo_get(struct pvr_bo *bo);
void pvr_bo_put(struct pvr_bo *bo);

/* A new buffer of `bytes`, zeroed and past the caches, `lock` its kind of
 * memory (AREA_CONTIGUOUS for what the display shows, E2.8), held once. */
int pvr_bo_make(const char *name, uint64_t bytes, enum area_lock lock, uint64_t flags, struct pvr_bo **out);

/* A buffer over an area that exists (a part of a window's surface, for the
 * GPU to draw into): the buffer takes over the caller's hold of it, and
 * deletes it when the last holder of the buffer goes. */
int pvr_bo_over(struct area *area, uint64_t flags, struct pvr_bo **out);

/* The request numbered nr, NULL when it is not one of these. */
const struct drm_request *pvr_bo_request(uint32_t nr);

/* The client's buffer of that handle, or NULL. */
struct pvr_bo *pvr_bo_find(const struct drm_client *c, uint32_t handle);

/* For `mmap`: the buffer that GET_BO_MMAP_OFFSET gave this offset for. NULL
 * for any other offset, one inside a buffer included, and for a buffer that
 * programs may not touch. */
struct area *pvr_bo_at(const struct drm_client *c, uint64_t offset);

/* Gives up every buffer of a client that closes. */
void pvr_bo_drop_all(struct drm_client *c);

/* The debugger's `pvr_bo`: every client's buffers. */
void pvr_bo_install_commands(void);

#endif
