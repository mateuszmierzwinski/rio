#include "kernel/kmsbuf.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "kernel/file.h"
#include "kernel/pvr_bo.h"
#include "kernel/pvr_prime.h"

#define OFFSET_SHIFT 30u               /* a dumb buffer's map offset is its handle's */
#define DISPLAY_REACH (1ull << 32)     /* the DC8200 fetches with 32-bit addresses */
#define FIRST_FB_ID 64u                /* past the card's objects and properties */

struct map_dumb {
    uint32_t handle, pad;
    uint64_t offset;
};

struct one_handle {
    uint32_t handle;
};

struct gem_close {
    uint32_t handle, pad;
};

struct prime_handle {
    uint32_t handle, flags;
    int32_t fd;
};

static uint32_t next_fb_id = FIRST_FB_ID;

void kmsbuf_init(struct kms_buffers *b) {
    (void)handles_init(&b->handles, b->slots, b->generations, KMS_BUFFER_SLOT_BITS);
    b->nfbs = 0;
}

static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    (void)handles_remove(ctx, handle);
    pvr_bo_put(obj);
    return true;
}

void kmsbuf_drop_all(struct kms_buffers *b) {
    for (uint32_t i = 0; i < b->nfbs; i++) {
        pvr_bo_put(b->fbs[i].bo);
    }
    b->nfbs = 0;
    (void)handles_each(&b->handles, drop_one, &b->handles);
}

/* ── buffers ───────────────────────────────────────────────────────────── */

bool kmsbuf_display_reaches(const struct pvr_bo *bo) {
    phys_t phys = 0;
    uint64_t run = 0;
    return bo->area->lock == AREA_CONTIGUOUS && area_phys(bo->area, 0, &phys, &run) == KERR_OK &&
           phys + (uint64_t)bo->area->pages * AREA_PAGE <= DISPLAY_REACH;
}

phys_t kmsbuf_phys(const struct pvr_bo *bo) {
    phys_t phys = 0;
    uint64_t run = 0;
    return area_phys(bo->area, 0, &phys, &run) == KERR_OK ? phys : 0;
}

/* A dumb buffer the display can show; KERR_NOMEM when the memory it was
 * given is out of the display's reach. */
static int32_t make_dumb(uint64_t size, struct pvr_bo **out) {
    int rc = pvr_bo_make("dumb_buffer", size, AREA_CONTIGUOUS, PVR_BO_ALLOW_CPU_USERSPACE_ACCESS, out);
    if (rc == KERR_OK && !kmsbuf_display_reaches(*out)) {
        pvr_bo_put(*out);
        rc = KERR_NOMEM;
    }
    return rc;
}

int32_t kmsbuf_create_dumb(struct kms_buffers *b, void *data) {
    struct kmsfb_dumb *d = data;
    struct pvr_bo *bo = NULL;
    uint32_t handle;
    int32_t rc = kmsfb_dumb_geometry(d);
    rc = rc != KERR_OK ? rc : make_dumb(d->size, &bo);
    if (rc != KERR_OK) {
        d->pitch = 0;
        d->size = 0;
        return rc;
    }
    handle = handles_add(&b->handles, bo);
    if (handle == 0u) {
        pvr_bo_put(bo);
        return KERR_NOSPC;
    }
    d->handle = handle;
    return KERR_OK;
}

int32_t kmsbuf_map_dumb(struct kms_buffers *b, void *data) {
    struct map_dumb *m = data;
    if (handles_find(&b->handles, m->handle) == NULL) {
        return KERR_NOENT;
    }
    m->offset = (uint64_t)m->handle << OFFSET_SHIFT;
    return KERR_OK;
}

/* The handle let go; KERR_INVAL for one the client has not (Linux's). */
static int32_t close_handle(struct kms_buffers *b, uint32_t handle) {
    struct pvr_bo *bo = handles_remove(&b->handles, handle);
    if (bo == NULL) {
        return KERR_INVAL;
    }
    pvr_bo_put(bo);
    return KERR_OK;
}

int32_t kmsbuf_destroy_dumb(struct kms_buffers *b, void *data) {
    return close_handle(b, ((const struct one_handle *)data)->handle);
}

int32_t kmsbuf_gem_close(struct kms_buffers *b, void *data) {
    return close_handle(b, ((const struct gem_close *)data)->handle);
}

struct area *kmsbuf_area_at(const struct kms_buffers *b, uint64_t offset) {
    const struct pvr_bo *bo = offset % (1ull << OFFSET_SHIFT) != 0u || offset >> OFFSET_SHIFT > UINT32_MAX
                                  ? NULL
                                  : handles_find(&b->handles, (uint32_t)(offset >> OFFSET_SHIFT));
    return bo == NULL ? NULL : bo->area;
}

/* ── framebuffers ──────────────────────────────────────────────────────── */

static bool size_of_handle(void *ctx, uint32_t handle, uint64_t *size) {
    const struct pvr_bo *bo = handles_find(ctx, handle);
    if (bo == NULL) {
        return false;
    }
    *size = (uint64_t)bo->area->pages * AREA_PAGE;
    return true;
}

/* A checked request as a framebuffer of the client's, its buffer held. */
static int32_t add_framebuffer(struct kms_buffers *b, struct kmsfb_cmd2 *r) {
    struct pvr_bo *bo;
    int32_t rc = kmsfb_check(r, size_of_handle, &b->handles);
    if (rc != KERR_OK) {
        return rc;
    }
    bo = handles_find(&b->handles, r->handles[0]);
    if (!kmsbuf_display_reaches(bo)) {
        return KERR_INVAL; /* memory the display cannot read: a GPU buffer, not a dumb one */
    }
    if (b->nfbs == KMS_FBS_MAX) {
        return KERR_NOSPC;
    }
    r->fb_id = next_fb_id++;
    pvr_bo_get(bo);
    b->fbs[b->nfbs++] = (struct kms_fb){r->fb_id, bo, *r};
    return KERR_OK;
}

int32_t kmsbuf_addfb2(struct kms_buffers *b, void *data) {
    return add_framebuffer(b, data);
}

int32_t kmsbuf_addfb(struct kms_buffers *b, void *data) {
    struct kmsfb_cmd *legacy = data;
    struct kmsfb_cmd2 r;
    int32_t rc = kmsfb_from_legacy(legacy, &r);
    rc = rc != KERR_OK ? rc : add_framebuffer(b, &r);
    legacy->fb_id = rc == KERR_OK ? r.fb_id : legacy->fb_id;
    return rc;
}

int32_t kmsbuf_rmfb(struct kms_buffers *b, void *data) {
    uint32_t id = ((const struct one_handle *)data)->handle;
    for (uint32_t i = 0; i < b->nfbs; i++) {
        if (b->fbs[i].id == id) {
            pvr_bo_put(b->fbs[i].bo);
            b->fbs[i] = b->fbs[--b->nfbs];
            return KERR_OK;
        }
    }
    return KERR_NOENT;
}

const struct kms_fb *kmsbuf_fb(const struct kms_buffers *b, uint32_t id) {
    for (uint32_t i = 0; i < b->nfbs; i++) {
        if (b->fbs[i].id == id) {
            return &b->fbs[i];
        }
    }
    return NULL;
}

uint32_t kmsbuf_fb_ids(const struct kms_buffers *b, uint32_t *out) {
    for (uint32_t i = 0; i < b->nfbs; i++) {
        out[i] = b->fbs[i].id;
    }
    return b->nfbs;
}

/* ── sharing ───────────────────────────────────────────────────────────── */

int32_t kmsbuf_handle_to_fd(struct kms_buffers *b, void *data) {
    struct prime_handle *p = data;
    struct pvr_bo *bo = handles_find(&b->handles, p->handle);
    int fd;
    if ((p->flags & ~(uint32_t)(O_CLOEXEC | O_RDWR)) != 0u) {
        return KERR_INVAL;
    }
    if (bo == NULL) {
        return KERR_NOENT;
    }
    fd = pvr_prime_export(bo, p->flags);
    if (fd < 0) {
        return fd;
    }
    p->fd = fd;
    return KERR_OK;
}

struct search {
    const struct pvr_bo *bo;
    uint32_t handle;
};

static bool is_it(uint32_t handle, void *obj, void *ctx) {
    struct search *s = ctx;
    s->handle = obj == s->bo ? handle : 0u;
    return s->handle == 0u;
}

/* A shared buffer under a handle of this client's: the one it has already
 * when it has it, as Linux gives. */
int32_t kmsbuf_fd_to_handle(struct kms_buffers *b, void *data) {
    struct prime_handle *p = data;
    int32_t why = KERR_OK;
    struct pvr_bo *bo = pvr_prime_buffer_of(p->fd, &why);
    struct search s = {bo, 0};
    if (bo == NULL) {
        return why;
    }
    (void)handles_each(&b->handles, is_it, &s);
    if (s.handle == 0u) {
        s.handle = handles_add(&b->handles, bo);
        if (s.handle == 0u) {
            return KERR_NOSPC;
        }
        pvr_bo_get(bo);
    }
    p->handle = s.handle;
    return KERR_OK;
}
