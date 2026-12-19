/* drm_syncobj — DRM's sync object requests over core/syncobj (plan C6.3):
 * create, destroy, wait, reset, signal, transfer, and the timeline's wait,
 * query and signal. Passing one to another process as a descriptor is not
 * there (EINVAL); Mesa asks for that only to share a semaphore. */
#ifndef MINIKERN_KERNEL_DRM_SYNCOBJ_H
#define MINIKERN_KERNEL_DRM_SYNCOBJ_H

#include <stdint.h>

#include "core/syncobj.h"
#include "kernel/drmdev.h"

void drm_syncobj_install(void);

/* The request numbered nr, NULL when it is not one of these. */
const struct drm_request *drm_syncobj_request(uint32_t nr);

/* Gives back every sync object of a client that closes. */
void drm_syncobj_drop_all(struct drm_client *c);

#endif
