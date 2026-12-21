/* drmcore — what every DRM node has, whatever device it is (plan E2.7):
 * the request envelope (the program's structure in and out, by the sizes and
 * directions both sides know, and the trace), the version answer, the ids
 * clients are told apart by, and a node's registration.
 *
 * The GPU (kernel/drmdev.c: card0, renderD128) and the display
 * (kernel/kmsdev.c: card1) are its two users; each keeps its own clients and
 * requests. */
#ifndef MINIKERN_KERNEL_DRMCORE_H
#define MINIKERN_KERNEL_DRMCORE_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

struct file_ops;
struct device_owner;

#define DRM_MAJOR 226u
#define DRM_DATA_MAX 256u /* the largest request of either device */

#define DRM_IOC_NR(code) ((code)&0xffu)
#define DRM_IOC_TYPE(code) ((code) >> 8 & 0xffu)
#define DRM_IOC_SIZE(code) ((code) >> 16 & 0x3fffu)

/* DRM_IOCTL_VERSION's structure. */
struct drm_version {
    int32_t major, minor, patch;
    uint32_t pad;
    uint64_t name_len, name;
    uint64_t date_len, date;
    uint64_t desc_len, desc;
};

/* Whether `code` is a DRM request at all ('d'); anything else is ENOTTY. */
bool drmcore_is_drm(uint32_t code);

/* One request: `known` is the code this kernel has for it, `code` the
 * program's. The sizes may differ — a program older or newer than this
 * kernel knows a shorter or a longer structure: what it does not give is
 * zero, and what it has no room for is not returned. `fn(ctx, data)` runs on
 * the copy; the copy goes back even when it fails, as Linux does. */
int32_t drmcore_run(uint32_t client_id, uint32_t known, uint32_t code, virt_t arg,
                    int32_t (*fn)(void *ctx, void *data), void *ctx);

/* DRM_IOCTL_VERSION's answer: the numbers, and as much of each text as the
 * program has room for, with each text's length. */
int32_t drmcore_version(void *data, int32_t major, const char *name, const char *date, const char *desc);

/* A new client's id: from 1, never used again, across every device — what
 * traces and the debugger show. */
uint32_t drmcore_next_client_id(void);

/* /dev/dri/<name> as DRM_MAJOR:minor, with `ops` and `priv` for its opens. */
int drmcore_install_node(const char *path, const struct file_ops *ops, void *priv, uint32_t minor,
                         const struct device_owner *owner);

#endif
