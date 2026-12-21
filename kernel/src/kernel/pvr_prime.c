/* pvr_prime — see pvr_prime.h. */
#include "kernel/pvr_prime.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "kernel/file.h"
#include "kernel/pvr_bo.h"
#include "kernel/uspace.h"

struct drm_prime_handle {
    uint32_t handle;
    uint32_t flags;
    int32_t fd;
};

/* ── the descriptor ─────────────────────────────────────────────────────── */

#define SYNC_REQUEST 0x40086200u /* DMA_BUF_IOCTL_SYNC */
#define SYNC_DIRECTIONS 3u       /* read, write */
#define SYNC_END 4u

static int32_t shared_ioctl(struct file *f, uint32_t request, virt_t arg) {
    uint64_t flags = 0;
    (void)f;
    if (request != SYNC_REQUEST) {
        return KERR_NOTTY;
    }
    if (uspace_copy_in(&flags, arg, sizeof flags) != KERR_OK) {
        return KERR_FAULT;
    }
    return (flags & ~(uint64_t)(SYNC_DIRECTIONS | SYNC_END)) != 0 || (flags & SYNC_DIRECTIONS) == 0 ? KERR_INVAL
                                                                                                   : KERR_OK;
}

/* It has a size and no reading: both are what makes `lseek` work here. */
static uint64_t shared_size(struct file *f) {
    const struct pvr_bo *bo = f->priv;
    return (uint64_t)bo->area->pages * AREA_PAGE;
}

static int32_t shared_pread(struct file *f, void *buf, uint32_t n, uint64_t off) {
    (void)f;
    (void)buf;
    (void)n;
    (void)off;
    return KERR_INVAL;
}

static int32_t shared_read(struct file *f, void *buf, uint32_t n) {
    return shared_pread(f, buf, n, 0);
}

static int32_t shared_write(struct file *f, const void *buf, uint32_t n) {
    (void)f;
    (void)buf;
    (void)n;
    return KERR_INVAL;
}

static struct area *shared_map(struct file *f, uint64_t offset, uint64_t *inside) {
    const struct pvr_bo *bo = f->priv;
    *inside = offset;
    return (bo->flags & PVR_BO_ALLOW_CPU_USERSPACE_ACCESS) == 0 ? NULL : bo->area;
}

static void shared_release(struct file *f) {
    pvr_bo_put(f->priv);
}

static const struct file_ops shared_ops = {
    .kind = "/dmabuf:",
    .read = shared_read,
    .write = shared_write,
    .release = shared_release,
    .ioctl = shared_ioctl,
    .pread = shared_pread,
    .map_area = shared_map,
    .size = shared_size,
};

/* ── the requests ───────────────────────────────────────────────────────── */

/* Without O_RDWR it can be mapped for writing all the same: so it is on Linux. */
static int install(struct pvr_bo *bo, uint32_t flags) {
    struct file *f = file_new(&shared_ops, bo, O_RDWR);
    int fd;
    if (f == NULL) {
        return KERR_NOMEM;
    }
    pvr_bo_get(bo);
    fd = fd_install(f); /* the file is its, also when it fails */
    if (fd >= 0 && (flags & O_CLOEXEC) != 0) {
        fd_set_cloexec(fd, true);
    }
    return fd;
}

int pvr_prime_export(struct pvr_bo *bo, uint32_t flags) {
    if ((flags & ~(O_CLOEXEC | O_RDWR)) != 0) {
        return KERR_INVAL;
    }
    return (bo->flags & PVR_BO_PM_FW_PROTECT) != 0 ? KERR_PERM : install(bo, flags);
}

struct pvr_bo *pvr_prime_buffer_of(int32_t fd, int32_t *why) {
    const struct file *f = fd_use(fd);
    if (f == NULL || f->ops != &shared_ops) {
        *why = f == NULL ? KERR_BADF : KERR_INVAL;
        return NULL;
    }
    return f->priv;
}

static int32_t handle_to_fd(struct drm_client *c, void *data) {
    struct drm_prime_handle *a = data;
    struct pvr_bo *bo = pvr_bo_find(c, a->handle);
    int fd;
    if ((a->flags & ~(O_CLOEXEC | O_RDWR)) != 0) {
        return KERR_INVAL;
    }
    if (bo == NULL) {
        return KERR_NOENT;
    }
    fd = pvr_prime_export(bo, a->flags);
    if (fd < 0) {
        return fd;
    }
    a->fd = fd;
    return KERR_OK;
}

struct search {
    struct pvr_bo *bo;
    uint32_t handle;
};

static bool is_it(uint32_t handle, void *obj, void *ctx) {
    struct search *s = ctx;
    s->handle = obj == s->bo ? handle : 0;
    return s->handle == 0;
}

static int32_t fd_to_handle(struct drm_client *c, void *data) {
    struct drm_prime_handle *a = data;
    int32_t why = KERR_OK;
    struct search s = {.bo = pvr_prime_buffer_of(a->fd, &why)};
    if (s.bo == NULL) {
        return why;
    }
    (void)handles_each(&c->buffers, is_it, &s);
    if (s.handle == 0) {
        s.handle = handles_add(&c->buffers, s.bo);
        if (s.handle == 0) {
            return KERR_NOSPC;
        }
        pvr_bo_get(s.bo);
    }
    a->handle = s.handle;
    return KERR_OK;
}

const struct drm_request *pvr_prime_request(uint32_t nr) {
    static const struct drm_request to_fd = {DRM_IOWR(0x2d, struct drm_prime_handle), true, handle_to_fd};
    static const struct drm_request to_handle = {DRM_IOWR(0x2e, struct drm_prime_handle), true, fd_to_handle};
    return nr == 0x2du ? &to_fd : nr == 0x2eu ? &to_handle : NULL;
}
