/* drm_trace — what programs ask of the GPU, recorded (plan C6.5).
 *
 * `echo 1 > /dev/rio-drmtrace` starts a new recording, `echo 0` stops it, and
 * reading gives what there is, one request a line:
 *
 *   ioctl(<client>, 0xc010640c, "\x14\x00…" => "\x14\x00…") = 0
 *
 * the form of the strace captures of the Linux oracle (refs/linux-oracle/
 * strace, plan A8.1), so tools/linux/ioctl_diff.py compares the two. The
 * errno is a number here and a name there; the first argument is the client,
 * there the descriptor. Off, it costs one test a request. */
#ifndef MINIKERN_KERNEL_DRM_TRACE_H
#define MINIKERN_KERNEL_DRM_TRACE_H

#include <stdint.h>

struct drm_client;

/* Makes the node; nothing is recorded until it is asked for. */
int drm_trace_install(void);

/* A copy of a request's structure before it runs, for drm_trace_call; NULL
 * when nothing is recorded. */
void *drm_trace_keep(const void *data, uint32_t bytes);

/* Records one request, `in` bytes as they came and `out` as they went back,
 * and frees `before`. Nothing for a NULL one. */
void drm_trace_call(const struct drm_client *c, uint32_t code, void *before, uint32_t in,
                    const void *after, uint32_t out, int32_t rc);

#endif
