/* pvr_freelist — the memory that the GPU takes for itself while it sorts
 * triangles into tiles (plan C8.2): lists of pages, in a buffer of the
 * program's that only the GPU may touch, with pages that the kernel adds when
 * the firmware asks. The requests CREATE_FREE_LIST and DESTROY_FREE_LIST, and
 * the firmware's to let one grow or, after a hang, to fill it anew, as
 * pvr_free_list.c of Linux 7.3.9 (GPL-2.0-only OR MIT; read for what it does). */
#ifndef MINIKERN_KERNEL_PVR_FREELIST_H
#define MINIKERN_KERNEL_PVR_FREELIST_H

#include <stdint.h>

#include "drivers/pvr/pvr_fw.h"
#include "kernel/drmdev.h"

struct pvr_target_data;
struct pvr_pages;

struct pvr_freelist {
    uint32_t id; /* the firmware's name for it */
    uint32_t refs;
    struct area *area; /* the program's buffer, held */
    uint32_t *entries; /* in it, where the kernel sees them: a page number each */
    uint64_t at;       /* its GPU address */
    uint32_t initial, most, grow, threshold; /* pages; the last in percent */
    uint32_t current, ready; /* in use by the GPU, and kept back for when it asks */
    struct pvr_pages *pages;
    struct pvr_fw_object firmware;
    struct pvr_target_data *targets; /* that use it as their own */
    struct pvr_freelist *next;
};

const struct drm_request *pvr_freelist_request(uint32_t nr);

/* The client's list of that handle, held; NULL for none. */
struct pvr_freelist *pvr_freelist_get(const struct drm_client *c, uint32_t handle);
void pvr_freelist_put(struct pvr_freelist *l); /* the last one may sleep */
void pvr_freelist_drop_all(struct drm_client *c);

/* What the firmware asks: kept by the first, without sleeping, and done by the
 * second, in a thread. */
void pvr_freelist_asked(const struct rogue_fwif_fwccb_cmd *cmd);
void pvr_freelist_serve(void);

#endif
