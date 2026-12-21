/* kmsbuf — the display card's buffers and framebuffers (plan E2.8,
 * docs/gpu/display-plan.md §4).
 *
 * A dumb buffer is a GPU buffer object (kernel/pvr_bo.h) of contiguous,
 * uncached memory the display can reach (below 4 GiB): so PRIME shares it
 * with the GPU's render node as any GPU buffer, and the GPU can draw into
 * it. A client names its buffers by handles and maps them through the card;
 * a framebuffer is a buffer with a format, size and pitch (core/kmsfb.h),
 * owned by the client that made it, and holds the buffer while it lives. A
 * program never gives the controller an address: only handles. */
#ifndef MINIKERN_KERNEL_KMSBUF_H
#define MINIKERN_KERNEL_KMSBUF_H

#include <stdbool.h>
#include <stdint.h>

#include "core/area.h"
#include "core/handles.h"
#include "core/kmsfb.h"

struct pvr_bo;

#define KMS_BUFFER_SLOT_BITS 8u /* 256 buffers a client */
#define KMS_FBS_MAX 32u         /* framebuffers a client */

struct kms_fb {
    uint32_t id;
    struct pvr_bo *bo;
    struct kmsfb_cmd2 cmd;
};

/* One client's buffers and framebuffers. */
struct kms_buffers {
    struct handles handles;
    void *slots[1u << KMS_BUFFER_SLOT_BITS];
    uint32_t generations[1u << KMS_BUFFER_SLOT_BITS];
    struct kms_fb fbs[KMS_FBS_MAX];
    uint32_t nfbs;
};

void kmsbuf_init(struct kms_buffers *b);

/* Gives everything back: the client is gone. */
void kmsbuf_drop_all(struct kms_buffers *b);

/* The requests, on the program's structure (copied in, and back). */
int32_t kmsbuf_create_dumb(struct kms_buffers *b, void *data);
int32_t kmsbuf_map_dumb(struct kms_buffers *b, void *data);
int32_t kmsbuf_destroy_dumb(struct kms_buffers *b, void *data);
int32_t kmsbuf_gem_close(struct kms_buffers *b, void *data);
int32_t kmsbuf_addfb(struct kms_buffers *b, void *data);
int32_t kmsbuf_addfb2(struct kms_buffers *b, void *data);
int32_t kmsbuf_rmfb(struct kms_buffers *b, void *data);
int32_t kmsbuf_handle_to_fd(struct kms_buffers *b, void *data);
int32_t kmsbuf_fd_to_handle(struct kms_buffers *b, void *data);

/* Whether the display can show this buffer's memory: one run, below 4 GiB. */
bool kmsbuf_display_reaches(const struct pvr_bo *bo);

/* Where a buffer the display reaches starts. */
phys_t kmsbuf_phys(const struct pvr_bo *bo);

/* For `mmap`: the area MAP_DUMB gave this offset for, NULL otherwise. */
struct area *kmsbuf_area_at(const struct kms_buffers *b, uint64_t offset);

/* The client's framebuffer `id`, or NULL. */
const struct kms_fb *kmsbuf_fb(const struct kms_buffers *b, uint32_t id);

/* The client's framebuffers' ids into `out` (KMS_FBS_MAX room); how many. */
uint32_t kmsbuf_fb_ids(const struct kms_buffers *b, uint32_t *out);

#endif
