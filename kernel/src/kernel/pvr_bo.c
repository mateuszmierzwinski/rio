/* pvr_bo — see pvr_bo.h. */
#include "kernel/pvr_bo.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "kernel/mem.h"
#include "lib/kfmt.h"

#define KNOWN_FLAGS \
    (PVR_BO_BYPASS_DEVICE_CACHE | PVR_BO_PM_FW_PROTECT | PVR_BO_ALLOW_CPU_USERSPACE_ACCESS)
#define OFFSET_SHIFT 30u /* a buffer is 1 GiB at most, and its offset is its handle's */

struct pvr_create_bo {
    uint64_t size;
    uint32_t handle, pad;
    uint64_t flags;
};

struct pvr_get_bo_mmap_offset {
    uint32_t handle, pad;
    uint64_t offset;
};

struct drm_gem_close {
    uint32_t handle, pad;
};

struct pvr_bo *pvr_bo_find(const struct drm_client *c, uint32_t handle) {
    return handles_find(&c->buffers, handle);
}

void pvr_bo_get(struct pvr_bo *bo) {
    bo->refs++;
}

void pvr_bo_put(struct pvr_bo *bo) {
    if (--bo->refs == 0) {
        (void)area_delete(bo->area); /* mappings hold it on */
        kfree(bo);
    }
}

static bool makes_sense(const struct pvr_create_bo *a) {
    const uint64_t never = PVR_BO_PM_FW_PROTECT | PVR_BO_ALLOW_CPU_USERSPACE_ACCESS;
    return a->pad == 0 && a->size != 0 && a->size % AREA_PAGE == 0 &&
           (a->flags & ~(uint64_t)KNOWN_FLAGS) == 0 && (a->flags & never) != never;
}

/* The area has no owner among the processes: a descriptor may outlive the one
 * that opened it, and the client gives its buffers up itself. */
int pvr_bo_make(const char *name, uint64_t bytes, enum area_lock lock, uint64_t flags, struct pvr_bo **out) {
    const struct area_request want = {.name = name, .bytes = bytes, .lock = lock, .cache = AREA_UNCACHED};
    struct pvr_bo *bo = kzalloc(sizeof *bo);
    int rc = bo == NULL || bytes > AREA_MAX_BYTES ? KERR_NOMEM : area_create(&want, &bo->area);
    if (rc != KERR_OK) {
        kfree(bo);
        return rc;
    }
    bo->refs = 1;
    bo->flags = flags;
    *out = bo;
    return KERR_OK;
}

int pvr_bo_over(struct area *area, uint64_t flags, struct pvr_bo **out) {
    struct pvr_bo *bo = kzalloc(sizeof *bo);
    if (bo == NULL) {
        return KERR_NOMEM;
    }
    bo->refs = 1;
    bo->area = area;
    bo->flags = flags;
    *out = bo;
    return KERR_OK;
}

static int32_t create_bo(struct drm_client *c, void *data) {
    struct pvr_create_bo *a = data;
    struct pvr_bo *bo = NULL;
    uint32_t handle;
    int rc = makes_sense(a) ? pvr_bo_make("gpu_buffer", a->size, AREA_FULL_LOCK, a->flags, &bo) : KERR_INVAL;
    if (rc != KERR_OK) {
        return rc;
    }
    handle = handles_add(&c->buffers, bo);
    if (handle == 0) {
        pvr_bo_put(bo);
        return KERR_NOSPC;
    }
    a->handle = handle;
    return KERR_OK;
}

static int32_t get_mmap_offset(struct drm_client *c, void *data) {
    struct pvr_get_bo_mmap_offset *a = data;
    if (a->pad != 0) {
        return KERR_INVAL;
    }
    if (pvr_bo_find(c, a->handle) == NULL) {
        return KERR_NOENT;
    }
    a->offset = (uint64_t)a->handle << OFFSET_SHIFT;
    return KERR_OK;
}

static int32_t close_buffer(struct drm_client *c, void *data) {
    const struct drm_gem_close *a = data;
    struct pvr_bo *bo = handles_remove(&c->buffers, a->handle);
    if (bo == NULL) {
        return KERR_INVAL;
    }
    pvr_bo_put(bo);
    return KERR_OK;
}

struct area *pvr_bo_at(const struct drm_client *c, uint64_t offset) {
    const struct pvr_bo *bo = offset % (1ull << OFFSET_SHIFT) != 0 || offset >> OFFSET_SHIFT > UINT32_MAX
                                  ? NULL
                                  : pvr_bo_find(c, (uint32_t)(offset >> OFFSET_SHIFT));
    return bo == NULL || (bo->flags & PVR_BO_ALLOW_CPU_USERSPACE_ACCESS) == 0 ? NULL : bo->area;
}

static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    (void)handles_remove(ctx, handle);
    pvr_bo_put(obj);
    return true;
}

void pvr_bo_drop_all(struct drm_client *c) {
    (void)handles_each(&c->buffers, drop_one, &c->buffers);
}

const struct drm_request *pvr_bo_request(uint32_t nr) {
    static const struct drm_request close = {DRM_IOW(0x09, struct drm_gem_close), true, close_buffer};
    static const struct drm_request create = {DRM_IOWR(0x41, struct pvr_create_bo), true, create_bo};
    static const struct drm_request offset = {DRM_IOWR(0x42, struct pvr_get_bo_mmap_offset), true,
                                              get_mmap_offset};
    switch (nr) {
    case 0x09:
        return &close;
    case 0x41:
        return &create;
    case 0x42:
        return &offset;
    default:
        return NULL;
    }
}

/* ── the debugger ───────────────────────────────────────────────────────── */

static bool say_one(uint32_t handle, void *obj, void *ctx) {
    const struct pvr_bo *bo = obj;
    const struct drm_client *c = ctx;
    char line[160];
    (void)kfmt_snprintf(line, sizeof line, "bo client=%u handle=%u area=%u bytes=%llu flags=0x%llx holders=%u\n",
                        c->id, handle, bo->area->object.id, (unsigned long long)bo->area->pages * AREA_PAGE,
                        (unsigned long long)bo->flags, bo->area->refs);
    kdl_io_puts(line);
    return true;
}

static int cmd_bo(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    for (struct drm_client *c = drmdev_first_client(); c != NULL; c = c->next) {
        (void)handles_each(&c->buffers, say_one, c);
    }
    return 0;
}

void pvr_bo_install_commands(void) {
    (void)kdl_add_command("pvr_bo", "every program's GPU buffers", cmd_bo, NULL);
}
