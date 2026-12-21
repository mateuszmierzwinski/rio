/* pvr_prime — a GPU buffer as a file descriptor (a "dma-buf"), so that another
 * open of the device, or another program, can use the same memory: DRM's
 * PRIME_HANDLE_TO_FD and PRIME_FD_TO_HANDLE, answering as Linux 7.3.9 does.
 *
 * A client that takes a descriptor of a buffer it already has gets the handle
 * it already has. The descriptor can be mapped, and `lseek` tells its size.
 * Nothing is to be flushed around an access (DMA_BUF_IOCTL_SYNC): buffers are
 * past the caches. Only this driver's descriptors can be taken. */
#ifndef MINIKERN_KERNEL_PVR_PRIME_H
#define MINIKERN_KERNEL_PVR_PRIME_H

#include <stdint.h>

#include "kernel/drmdev.h"

/* The request numbered nr, NULL when it is not one of these. */
const struct drm_request *pvr_prime_request(uint32_t nr);

struct pvr_bo;

/* A buffer as a new descriptor of this kind, for any device that has one (the
 * display card shares its dumb buffers so, E2.8); `flags` O_CLOEXEC and
 * O_RDWR. The descriptor holds the buffer. The fd, or KERR_INVAL, KERR_PERM. */
int pvr_prime_export(struct pvr_bo *bo, uint32_t flags);

/* The buffer behind descriptor `fd`, held by the call while it runs; NULL and
 * `*why` KERR_BADF (no such descriptor) or KERR_INVAL (not one of these). */
struct pvr_bo *pvr_prime_buffer_of(int32_t fd, int32_t *why);

#endif
