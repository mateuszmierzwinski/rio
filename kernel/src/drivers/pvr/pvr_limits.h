/* pvr_limits — what a core's features come to: the numbers that Mesa builds
 * its shaders and jobs by (plan C6.4). As pvr_drv.c and pvr_free_list.c of
 * Linux 7.3.9 reckon them. Pure. */
#ifndef MINIKERN_DRIVERS_PVR_LIMITS_H
#define MINIKERN_DRIVERS_PVR_LIMITS_H

#include <stdint.h>

#include "pvr_device.h"

struct pvr_limits {
    uint32_t phantoms;
    uint32_t free_list_min_pages, free_list_max_pages;
    uint32_t common_store_region, common_store_partitions;
    uint32_t coefficients;
    uint32_t local_memory; /* of a compute kernel, in registers */
};

struct pvr_limits pvr_limits_of(const struct pvr_device *core);

#endif
