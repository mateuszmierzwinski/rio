/* drm_syncobj — see drm_syncobj.h. */
#include "kernel/drm_syncobj.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/mem.h"
#include "kernel/pvr_sched.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"

#define CREATE_SIGNALED 1u
#define WAIT_DEADLINE 8u /* a hint for the GPU's clock; there is nothing to hint to */
#define QUERY_LAST_SUBMITTED 1u
#define HANDLES_MAX (1u << DRM_SYNCOBJ_SLOT_BITS) /* in one request: all a client can have */

/* Who waits for any change of any fence or sync object: they look again. */
static const char changes;

static void wake_the_waiters(void) {
    (void)sched_wake_on(&changes, UINT32_MAX);
    pvr_sched_look_again();
}

static struct syncobj *find(const struct drm_client *c, uint32_t handle) {
    return handles_find(&c->syncobjs, handle);
}

/* Copies an array of the program's in: kmalloc'd, or NULL and *rc. */
static void *copy_array(virt_t from, uint32_t count, uint32_t each, int32_t *rc) {
    void *array = kmalloc(count * each);
    *rc = array == NULL ? KERR_NOMEM : KERR_OK;
    if (array != NULL && uspace_copy_in(array, from, count * each) != KERR_OK) {
        kfree(array);
        array = NULL;
        *rc = KERR_FAULT;
    }
    return array;
}

/* ── create, destroy ────────────────────────────────────────────────────── */

struct drm_syncobj_create {
    uint32_t handle, flags;
};

static int32_t create(struct drm_client *c, void *data) {
    struct drm_syncobj_create *a = data;
    struct syncobj *s;
    if ((a->flags & ~CREATE_SIGNALED) != 0) {
        return KERR_INVAL;
    }
    s = syncobj_create();
    if (s != NULL && (a->flags & CREATE_SIGNALED) != 0) {
        s->fence = sync_fence_create(true);
    }
    if (s == NULL || ((a->flags & CREATE_SIGNALED) != 0 && s->fence == NULL)) {
        syncobj_put(s);
        return KERR_NOMEM;
    }
    a->handle = handles_add(&c->syncobjs, s);
    if (a->handle == 0) {
        syncobj_put(s);
        return KERR_NOSPC; /* what Linux's handle allocator answers when full */
    }
    return KERR_OK;
}

struct drm_syncobj_destroy {
    uint32_t handle, pad;
};

static int32_t destroy(struct drm_client *c, void *data) {
    const struct drm_syncobj_destroy *a = data;
    struct syncobj *s = a->pad != 0 ? NULL : handles_remove(&c->syncobjs, a->handle);
    syncobj_put(s);
    return s == NULL ? KERR_INVAL : KERR_OK;
}

static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    (void)handle;
    (void)ctx;
    syncobj_put(obj);
    return true;
}

void drm_syncobj_drop_all(struct drm_client *c) {
    (void)handles_each(&c->syncobjs, drop_one, NULL);
}

/* ── waiting ────────────────────────────────────────────────────────────── */

struct drm_syncobj_wait {
    uint64_t handles;
    int64_t timeout_ns;
    uint32_t count, flags, first, pad;
    uint64_t deadline_ns;
};

struct drm_syncobj_timeline_wait {
    uint64_t handles, points;
    int64_t timeout_ns;
    uint32_t count, flags, first, pad;
    uint64_t deadline_ns;
};

/* Takes a reference to every object the program named. The wait holds what it
 * took so far when this fails. */
static int32_t take_objects(const struct drm_client *c, struct sync_wait *w, virt_t handles,
                            virt_t points, uint32_t count) {
    int32_t rc = KERR_OK;
    uint32_t *names = copy_array(handles, count, sizeof *names, &rc);
    uint64_t *at = names == NULL || points == 0 ? NULL : copy_array(points, count, sizeof *at, &rc);
    for (; rc == KERR_OK && w->count < count; w->count++) {
        struct syncobj *s = find(c, names[w->count]);
        if (s == NULL) {
            rc = KERR_NOENT;
            break;
        }
        w->of[w->count] = (struct sync_wait_one){.obj = syncobj_get(s),
                                                 .point = at == NULL ? 0 : at[w->count]};
    }
    kfree(at);
    kfree(names);
    return rc;
}

/* Until the wait is over, its time is up (an absolute time; INT64_MAX and
 * beyond is never), or a signal comes. */
static int32_t wait_for(struct sync_wait *w, int64_t until_ns) {
    for (;;) {
        int rc = sync_wait_look(w);
        if (rc != 0) {
            return rc < 0 ? rc : KERR_OK;
        }
        if (until_ns <= 0 || timer_ns() >= (uint64_t)until_ns) {
            return KERR_TIME;
        }
        if (sched_signal_pending()) {
            return KERR_INTR;
        }
        (void)sched_wait_on(&changes, until_ns == INT64_MAX ? 0 : (uint64_t)until_ns);
    }
}

static int32_t wait_on_handles(struct drm_client *c, struct drm_syncobj_timeline_wait *a) {
    struct sync_wait w = {.flags = a->flags & ~WAIT_DEADLINE, .first = UINT32_MAX};
    int32_t rc;
    if (a->count == 0) {
        return KERR_OK;
    }
    if (a->count > HANDLES_MAX) {
        return KERR_INVAL;
    }
    w.of = kzalloc(a->count * (uint32_t)sizeof *w.of);
    if (w.of == NULL) {
        return KERR_NOMEM;
    }
    rc = take_objects(c, &w, a->handles, a->points, a->count);
    rc = rc != KERR_OK ? rc : wait_for(&w, a->timeout_ns);
    a->first = rc == KERR_OK ? w.first : a->first;
    sync_wait_end(&w);
    kfree(w.of);
    return rc;
}

static int32_t wait_binary(struct drm_client *c, void *data) {
    struct drm_syncobj_wait *a = data;
    struct drm_syncobj_timeline_wait t = {.handles = a->handles,
                                          .timeout_ns = a->timeout_ns,
                                          .count = a->count,
                                          .flags = a->flags,
                                          .first = a->first};
    int32_t rc = (a->flags & ~(SYNC_WAIT_ALL | SYNC_WAIT_FOR_SUBMIT | WAIT_DEADLINE)) != 0
                     ? KERR_INVAL
                     : wait_on_handles(c, &t);
    a->first = t.first;
    return rc;
}

static int32_t wait_timeline(struct drm_client *c, void *data) {
    struct drm_syncobj_timeline_wait *a = data;
    const uint32_t known = SYNC_WAIT_ALL | SYNC_WAIT_FOR_SUBMIT | SYNC_WAIT_AVAILABLE | WAIT_DEADLINE;
    return (a->flags & ~known) != 0 ? KERR_INVAL : wait_on_handles(c, a);
}

/* ── reset, signal, query ───────────────────────────────────────────────── */

struct drm_syncobj_array {
    uint64_t handles;
    uint32_t count, pad;
};

struct drm_syncobj_timeline_array {
    uint64_t handles, points;
    uint32_t count, flags;
};

/* One step for each object of a list, with its point. */
typedef int32_t (*each_fn)(struct syncobj *s, uint64_t *point, uint32_t flags);

static int32_t for_each_handle(struct drm_client *c, const struct drm_syncobj_timeline_array *a,
                               uint64_t *points, each_fn fn) {
    struct sync_wait w = {0}; /* only to hold the objects */
    int32_t rc;
    if (a->count == 0 || a->count > HANDLES_MAX) {
        return KERR_INVAL;
    }
    w.of = kzalloc(a->count * (uint32_t)sizeof *w.of);
    if (w.of == NULL) {
        return KERR_NOMEM;
    }
    rc = take_objects(c, &w, a->handles, 0, a->count);
    for (uint32_t i = 0; rc == KERR_OK && i < a->count; i++) {
        rc = fn(w.of[i].obj, points == NULL ? NULL : &points[i], a->flags);
    }
    sync_wait_end(&w);
    kfree(w.of);
    return rc;
}

static int32_t reset_one(struct syncobj *s, uint64_t *point, uint32_t flags) {
    (void)point;
    (void)flags;
    syncobj_replace(s, NULL);
    return KERR_OK;
}

/* Gives it a fence that is signalled: the object's only one, or a point's. */
static int32_t signal_one(struct syncobj *s, uint64_t *point, uint32_t flags) {
    struct sync_fence *f;
    (void)flags;
    if (point != NULL) {
        return syncobj_add_point(s, NULL, *point);
    }
    f = sync_fence_create(true);
    if (f == NULL) {
        return KERR_NOMEM;
    }
    syncobj_replace(s, f);
    sync_fence_put(f);
    return KERR_OK;
}

static int32_t query_one(struct syncobj *s, uint64_t *point, uint32_t flags) {
    *point = (flags & QUERY_LAST_SUBMITTED) != 0 ? syncobj_submitted(s) : syncobj_reached(s);
    return KERR_OK;
}

static int32_t on_array(struct drm_client *c, const void *data, each_fn fn) {
    const struct drm_syncobj_array *a = data;
    const struct drm_syncobj_timeline_array t = {.handles = a->handles, .count = a->count};
    return a->pad != 0 ? KERR_INVAL : for_each_handle(c, &t, NULL, fn);
}

static int32_t reset(struct drm_client *c, void *data) {
    return on_array(c, data, reset_one);
}

static int32_t signal_binary(struct drm_client *c, void *data) {
    return on_array(c, data, signal_one);
}

static int32_t signal_timeline(struct drm_client *c, void *data) {
    const struct drm_syncobj_timeline_array *a = data;
    uint64_t *points;
    int32_t rc;
    if (a->flags != 0 || a->count == 0 || a->count > HANDLES_MAX) {
        return KERR_INVAL;
    }
    points = a->points == 0 ? kzalloc(a->count * 8u) : copy_array(a->points, a->count, 8u, &rc);
    if (points == NULL) {
        return a->points == 0 ? KERR_NOMEM : rc;
    }
    rc = for_each_handle(c, a, points, signal_one);
    kfree(points);
    return rc;
}

static int32_t query(struct drm_client *c, void *data) {
    const struct drm_syncobj_timeline_array *a = data;
    uint64_t *points;
    int32_t rc;
    if ((a->flags & ~QUERY_LAST_SUBMITTED) != 0 || a->count == 0 || a->count > HANDLES_MAX) {
        return KERR_INVAL;
    }
    points = kzalloc(a->count * 8u);
    if (points == NULL) {
        return KERR_NOMEM;
    }
    rc = for_each_handle(c, a, points, query_one);
    if (rc == KERR_OK && uspace_copy_out(a->points, points, a->count * 8u) != KERR_OK) {
        rc = KERR_FAULT;
    }
    kfree(points);
    return rc;
}

/* ── transfer ───────────────────────────────────────────────────────────── */

struct drm_syncobj_transfer {
    uint32_t from, to;
    uint64_t from_point, to_point;
    uint32_t flags, pad;
};

/* The fence to move. With WAIT_FOR_SUBMIT it may come later: up to Linux's
 * five seconds, as there is no time to give in the request. */
static int32_t fence_to_move(struct syncobj *s, const struct drm_syncobj_transfer *a,
                             struct sync_fence **f) {
    struct sync_wait_one one = {.obj = syncobj_get(s), .point = a->from_point};
    struct sync_wait w = {.of = &one, .count = 1, .flags = SYNC_WAIT_AVAILABLE};
    int32_t rc = KERR_OK;
    if ((a->flags & SYNC_WAIT_FOR_SUBMIT) != 0) {
        rc = wait_for(&w, (int64_t)(timer_ns() + 5000000000ull));
    }
    rc = rc != KERR_OK ? rc : syncobj_find(s, a->from_point, f);
    sync_wait_end(&w);
    return rc;
}

static int32_t place(struct syncobj *to, struct sync_fence *f, uint64_t point) {
    if (point != 0) {
        return syncobj_add_point(to, f, point);
    }
    if (f == NULL) { /* reached long ago */
        return signal_one(to, NULL, 0);
    }
    syncobj_replace(to, f);
    return KERR_OK;
}

static int32_t transfer(struct drm_client *c, void *data) {
    const struct drm_syncobj_transfer *a = data;
    struct syncobj *from = find(c, a->from), *to = find(c, a->to);
    struct sync_fence *f = NULL;
    int32_t rc;
    if (a->pad != 0) {
        return KERR_INVAL;
    }
    if (from == NULL || to == NULL) {
        return KERR_NOENT;
    }
    if ((a->flags & ~SYNC_WAIT_FOR_SUBMIT) != 0) {
        return KERR_INVAL;
    }
    (void)syncobj_get(to); /* the wait may sleep, and the program destroy it */
    rc = fence_to_move(from, a, &f);
    rc = rc != KERR_OK ? rc : place(to, f, a->to_point);
    sync_fence_put(f);
    syncobj_put(to);
    return rc;
}

/* ── the table ──────────────────────────────────────────────────────────── */

static const struct drm_request requests[] = {
    {DRM_IOWR(0xbf, struct drm_syncobj_create), true, create},
    {DRM_IOWR(0xc0, struct drm_syncobj_destroy), true, destroy},
    {DRM_IOWR(0xc3, struct drm_syncobj_wait), true, wait_binary},
    {DRM_IOWR(0xc4, struct drm_syncobj_array), true, reset},
    {DRM_IOWR(0xc5, struct drm_syncobj_array), true, signal_binary},
    {DRM_IOWR(0xca, struct drm_syncobj_timeline_wait), true, wait_timeline},
    {DRM_IOWR(0xcb, struct drm_syncobj_timeline_array), true, query},
    {DRM_IOWR(0xcc, struct drm_syncobj_transfer), true, transfer},
    {DRM_IOWR(0xcd, struct drm_syncobj_timeline_array), true, signal_timeline},
};

const struct drm_request *drm_syncobj_request(uint32_t nr) {
    for (uint32_t i = 0; i < sizeof requests / sizeof requests[0]; i++) {
        if ((requests[i].code & 0xffu) == nr) {
            return &requests[i];
        }
    }
    return NULL;
}

void drm_syncobj_install(void) {
    static const struct sync_ports ports = {
        .alloc = kzalloc, .release = kfree, .changed = wake_the_waiters};
    sync_init(&ports);
}
