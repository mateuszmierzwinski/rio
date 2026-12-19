/* drmdev — the GPU's device nodes (plan C6.1): /dev/dri/card0 (226:0) and
 * /dev/dri/renderD128 (226:128), as libdrm looks for them.
 *
 * Every open of either is a client of its own, which is where its buffers,
 * contexts and handles will hang (C6.2 on). There is one GPU, so one of each.
 * No request is known yet: one of DRM's answers EINVAL and any other ENOTTY,
 * as Linux's do for a number they do not have. */
#ifndef MINIKERN_KERNEL_DRMDEV_H
#define MINIKERN_KERNEL_DRMDEV_H

#include <stdbool.h>
#include <stdint.h>

/* One open. */
struct drm_client {
    uint32_t id;  /* from 1, never used again: what the debugger shows */
    bool primary; /* card0: the node that may become master */
};

int drmdev_install(void);

/* How many are open now. */
uint32_t drmdev_clients(void);

#endif
