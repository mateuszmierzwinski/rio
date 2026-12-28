/* vpu_node — the video unit for programs: `/dev/video-decoder` (root and the
 * `video` group, one holder at a time). Not V4L2: the few calls a player
 * needs, and frames that go to the screen without passing through it.
 *
 *   write()        more of a raw H.264 stream (Annex B): **whole pictures
 *                  (access units), each call taken whole or not at all**.
 *                  The unit decodes what it has been given as whole
 *                  pictures: one that arrived in two calls can come out
 *                  broken. With no room for all of a call, a blocking
 *                  descriptor waits for it (another thread's NEXT makes
 *                  it) and a non-blocking one says EAGAIN; a call larger
 *                  than the unit's buffer (4 MiB) is EFBIG.
 *   VPU_IOC_NEXT   decodes until a frame comes out for showing and says
 *                  which. EAGAIN: the unit wants more of the stream first.
 *                  **Asked when the unit has nothing left to decode, it
 *                  answers only after some 40 ms** (the unit's own "stream
 *                  empty", which must be heard out): a program asks once
 *                  for each picture it wrote, not "anything else?" after
 *                  every frame.
 *                  `ended` set: the stream is over.
 *   VPU_IOC_SHOW   that frame on the screen now: the display controller
 *                  scans it as it is (NV12), scaled to the screen. The
 *                  decoder gets it back two frames later.
 *   VPU_IOC_DROP   that frame back to the decoder unseen (it came too late),
 *                  or once the program is done with its memory (below).
 *   VPU_IOC_FRAME_GPU  that frame's memory as a buffer of the GPU's kind (a
 *                  dma-buf, the call's result): whole pages around it, with
 *                  where the frame begins in them and where its chroma
 *                  begins in the frame (NV12, `stride` bytes a row, the
 *                  luma first). GL or Vulkan samples it as it lies: no
 *                  pixel passes a processor. For a program that shows the
 *                  film in a window of its own (VLC) and not on the plane;
 *                  it gives the frame back with DROP when the GPU has read
 *                  it. ENOTTY without the GPU's nodes.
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

struct vpu_frame_gpu {
    uint32_t index;     /* in: the frame */
    uint32_t inside;    /* out: where the frame begins in the buffer */
    uint32_t chroma_at; /* out: where its chroma begins, from the frame's start */
    uint32_t reserved;
};
#define VPU_IOC_FRAME_GPU 0xc0105605u /* _IOWR('V', 5, struct vpu_frame_gpu) */

/* A frame for a processor to read (2026-12-27, for a program that copies
 * its frames out: Firefox's decoder module): `mmap` of the device, shared
 * and read-only, is the frames' memory, and this says where in it frame
 * `index` lies and where its chroma begins. NV12, rows of the stride that
 * VPU_IOC_NEXT told. The call drops the frame from the processors' caches:
 * ask it again for each frame, also one whose place was told before, or the
 * bytes read are an earlier frame's. Copy it out and give it back
 * (VPU_IOC_DROP). */
struct vpu_frame_at {
    uint32_t index;     /* in: the frame */
    uint32_t chroma_at; /* out: where its chroma begins, from the frame's start */
    uint32_t bytes;     /* out: the frame's length */
    uint32_t reserved;
    uint64_t offset;    /* out: where the frame begins in the mapping */
};
#define VPU_IOC_FRAME_AT 0xc0185606u /* _IOWR('V', 6, struct vpu_frame_at) */

/* How a part of an area becomes a GPU buffer's descriptor: set with the
 * GPU's nodes, by the composition root (namedarea.h has the same port). */
struct area;
void vpu_node_set_gpu_export(int32_t (*export)(struct area *part));

/* Registers the node. Once, from the composition root. */
int vpu_node_install(const struct device_owner *owner);

/* One line for /proc/vpu: `node_frames_given`, the frames handed to programs
 * since the boot. Returns what it wrote. */
uint32_t vpu_node_status(char *out, uint32_t room);

#endif
