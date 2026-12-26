/* vpu_node — the video unit for programs: `/dev/video-decoder` (root and the
 * `video` group, one holder at a time). Not V4L2: the few calls a player
 * needs, and frames that go to the screen without passing through it.
 *
 *   write()        more of a raw H.264 stream (Annex B). A short count when
 *                  the unit's buffer fills; with it full, a blocking
 *                  descriptor waits for room (another thread's NEXT makes
 *                  it) and a non-blocking one says EAGAIN.
 *   VPU_IOC_NEXT   decodes until a frame comes out for showing and says
 *                  which. EAGAIN: the unit wants more of the stream first.
 *                  `ended` set: the stream is over.
 *   VPU_IOC_SHOW   that frame on the screen now: the display controller
 *                  scans it as it is (NV12), scaled to the screen. The
 *                  decoder gets it back two frames later.
 *   VPU_IOC_DROP   that frame back to the decoder unseen (it came too late).
 *   VPU_IOC_END    nothing more will be written.
 *   close()        the picture leaves the screen, the session ends.
 *
 * Frames come out in the order they are shown; whoever feeds the stream
 * knows their times. */
#ifndef MINIKERN_KERNEL_VPU_NODE_H
#define MINIKERN_KERNEL_VPU_NODE_H

#include <stdint.h>

#include "kernel/synthfs.h"

#define VPU_NODE_PATH "/dev/video-decoder"

struct vpu_frame_info {
    uint32_t index;          /* the frame, for SHOW or DROP */
    uint32_t width, height;  /* the picture */
    uint32_t stride;
    uint32_t rate_num, rate_den; /* the stream's own rate, in fields for H.264 */
    uint32_t ended;          /* 1: no frame, the stream is over */
    uint32_t reserved;
};

#define VPU_IOC_NEXT 0x80205601u /* _IOR('V', 1, struct vpu_frame_info) */
#define VPU_IOC_SHOW 0x40045602u /* _IOW('V', 2, uint32_t) */
#define VPU_IOC_DROP 0x40045603u /* _IOW('V', 3, uint32_t) */
#define VPU_IOC_END 0x00005604u  /* _IO('V', 4) */

/* Registers the node. Once, from the composition root. */
int vpu_node_install(const struct device_owner *owner);

#endif
