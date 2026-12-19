/* pvr_query — DRM_IOCTL_PVR_DEV_QUERY: what the GPU is and has, for Mesa (plan
 * C6.4). Every answer, refusals included, is the one of Linux 7.3.9
 * (refs/linux-oracle/dev-query.txt, tests/userland/pvrquery), but for a
 * structure said to be over 1 MiB long, whose rest is not looked at: E2BIG. */
#ifndef MINIKERN_KERNEL_PVR_QUERY_H
#define MINIKERN_KERNEL_PVR_QUERY_H

#include <stdint.h>

#include "kernel/drmdev.h"

/* The request numbered nr, NULL when it is not this one. */
const struct drm_request *pvr_query_request(uint32_t nr);

#endif
