/* pvr_target — what the GPU keeps of a picture while it draws it (plan C8.3):
 * the requests CREATE_HWRT_DATASET and DESTROY_HWRT_DATASET, as pvr_hwrt.c of
 * Linux 7.3.9 (GPL-2.0-only OR MIT; read for what it does). Two sets of data,
 * so that a program may sort one picture's triangles while it paints another. */
#ifndef MINIKERN_KERNEL_PVR_TARGET_H
#define MINIKERN_KERNEL_PVR_TARGET_H

#include <stdint.h>

#include "core/syncobj.h"
#include "drivers/pvr/pvr_fw.h"
#include "kernel/drmdev.h"
#include "kernel/pvr_freelist.h"

struct pvr_target;

struct pvr_target_data {
    struct pvr_target *target;
    struct rogue_fwif_hwrtdata told;
    struct pvr_fw_object firmware;
    struct pvr_fw_object layers[2]; /* only of a picture with several */
    /* The last jobs that sort into it and that paint from it: who sorts waits
     * for both, who paints for the first. Held, or NULL. */
    struct sync_fence *sorted, *painted;
    struct pvr_target_data *next; /* with the same free list */
};

struct pvr_target {
    uint32_t refs;
    struct pvr_freelist *lists[2]; /* its own, and the one all share; held */
    uint32_t layers;
    struct rogue_fwif_hwrtdata_common told;
    struct pvr_fw_object firmware;
    struct pvr_target_data data[2];
};

const struct drm_request *pvr_target_request(uint32_t nr);

/* Data `index` of the client's target of that handle, held; NULL for none. */
struct pvr_target_data *pvr_target_get(const struct drm_client *c, uint32_t handle, uint32_t index);
void pvr_target_put(struct pvr_target_data *d); /* the last one may sleep */
void pvr_target_drop_all(struct drm_client *c);

/* After a hang: what is in these, linked by `next`, is not to be painted. */
void pvr_target_void(struct pvr_target_data *d);

#endif
