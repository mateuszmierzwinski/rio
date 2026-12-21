/* pvr_submit — see pvr_submit.h. */
#include "kernel/pvr_submit.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "drivers/pvr/pvr_gpu.h"
#include "kernel/mem.h"
#include "kernel/pvr_ctx.h"
#include "kernel/pvr_sched.h"
#include "kernel/pvr_uobj.h"
#include "kernel/sched.h"
#include "pvr_rogue_fwif_client.h"
#include "pvr_stream_defs.h"

#define FRAGMENT_PARTIAL 64u /* a flag that makes it another command */
#define JOBS_MAX 1024u /* in one request; and of sync operations in one job */
#define SYNC_SIGNAL 0x80000000u
#define SYNC_TYPE 0xfu
#define SYNC_BINARY 0u
#define SYNC_TIMELINE 1u

struct job_args {
    uint32_t type, context, flags, stream_bytes;
    uint64_t stream;
    struct pvr_uobj_list sync_ops;
    uint32_t target, target_index;
};

struct sync_op {
    uint32_t handle, flags;
    uint64_t point;
};

/* What one point of one sync object will hold after the request. */
struct signal {
    uint32_t handle;
    uint64_t point;
    struct syncobj *obj;      /* held */
    struct sync_fence *fence; /* held: the last job's that signals it, so far */
    struct signal *next;
};

struct one {
    struct pvr_job *job;
    struct sync_op *ops;
    uint32_t count;
};

struct batch {
    const struct drm_client *client;
    struct job_args *args;
    struct one *of;
    uint32_t count;
    struct signal *signals;
};

/* ── a job's command ────────────────────────────────────────────────────── */

/* One bit of a program's flags, and what it is for the firmware. */
struct flag {
    uint32_t theirs, ours;
};

static uint32_t translate(uint32_t flags, const struct flag *all, uint32_t n) {
    uint32_t out = 0;
    for (uint32_t i = 0; i < n; i++) {
        out |= (flags & all[i].theirs) != 0 ? all[i].ours : 0;
    }
    return out;
}

/* What each type of job is made of. */
struct kind {
    enum pvr_ctx_type context;
    uint32_t command;
    uint32_t flags; /* that a program may set */
    const struct pvr_stream_cmd_defs *stream;
    uint32_t flags_at; /* in the command */
    const struct flag *translation;
    uint32_t translations;
};

static const struct kind *kind_of(uint32_t type) {
    static const struct flag compute[] = {{1, ROGUE_COMPUTE_FLAG_PREVENT_ALL_OVERLAP},
                                          {2, ROGUE_COMPUTE_FLAG_SINGLE_CORE}};
    static const struct flag transfer[] = {{1, ROGUE_TRANSFER_FLAGS_SINGLE_CORE}};
    static const struct flag geometry[] = {
        {1, ROGUE_GEOM_FLAGS_FIRSTKICK}, {2, ROGUE_GEOM_FLAGS_LASTKICK}, {4, ROGUE_GEOM_FLAGS_SINGLE_CORE}};
    static const struct flag fragment[] = {
        {1, ROGUE_FRAG_FLAGS_SINGLE_CORE},   {2, ROGUE_FRAG_FLAGS_DEPTHBUFFER},
        {4, ROGUE_FRAG_FLAGS_STENCILBUFFER}, {8, ROGUE_FRAG_FLAGS_PREVENT_CDM_OVERLAP},
        {16, ROGUE_FRAG_FLAGS_SCRATCHBUFFER}, {32, ROGUE_FRAG_FLAGS_GET_VIS_RESULTS},
        {128, ROGUE_FRAG_FLAGS_DISABLE_PIXELMERGE}};
    static const struct kind kinds[PVR_JOB_TYPES] = {
        [PVR_JOB_GEOMETRY] = {PVR_CTX_RENDER, ROGUE_FWIF_CCB_CMD_TYPE_GEOM, 7, &pvr_cmd_geom_stream,
                              offsetof(struct rogue_fwif_cmd_geom, flags), geometry, 3},
        [PVR_JOB_FRAGMENT] = {PVR_CTX_RENDER, ROGUE_FWIF_CCB_CMD_TYPE_FRAG, 0xff, &pvr_cmd_frag_stream,
                              offsetof(struct rogue_fwif_cmd_frag, flags), fragment, 7},
        [PVR_JOB_COMPUTE] = {PVR_CTX_COMPUTE, ROGUE_FWIF_CCB_CMD_TYPE_CDM, 3, &pvr_cmd_compute_stream,
                             offsetof(struct rogue_fwif_cmd_compute, flags), compute, 2},
        [PVR_JOB_TRANSFER] = {PVR_CTX_TRANSFER, ROGUE_FWIF_CCB_CMD_TYPE_TQ_3D, 1, &pvr_cmd_transfer_stream,
                              offsetof(struct rogue_fwif_cmd_transfer, flags), transfer, 1},
    };
    return type < PVR_JOB_TYPES ? &kinds[type] : NULL;
}

/* Both begin with the same structure, which names the picture. */
static void name_the_target(struct pvr_job *j) {
    if (j->target != NULL) {
        ((struct rogue_fwif_cmd_geom_frag_shared *)j->data)->hwrt_data_fw_addr = j->target->firmware.address;
    }
}

static int make_command(struct pvr_job *j, const struct job_args *a, const struct kind *k) {
    void *stream = NULL;
    int rc = pvr_uobj_copy(&stream, a->stream, a->stream_bytes);
    if (rc != KERR_OK) {
        return rc;
    }
    j->command = j->type == PVR_JOB_FRAGMENT && (a->flags & FRAGMENT_PARTIAL) != 0 ? ROGUE_FWIF_CCB_CMD_TYPE_FRAG_PR
                                                                                  : k->command;
    j->bytes = (uint32_t)k->stream->dest_size;
    j->data = kzalloc(j->bytes);
    rc = j->data == NULL ? KERR_NOMEM
         : pvr_stream_process(&pvr_gpu()->core, k->stream, stream, a->stream_bytes, j->data) != 0 ? KERR_INVAL
                                                                                                   : KERR_OK;
    kfree(stream);
    if (rc == KERR_OK) {
        uint32_t flags = translate(a->flags, k->translation, k->translations);
        *(uint32_t *)((uint8_t *)j->data + k->flags_at) = flags;
        name_the_target(j);
    }
    return rc;
}

/* ── a job ──────────────────────────────────────────────────────────────── */

static int fit_in(struct pvr_job *j) {
    if (j->ctx->faulty) {
        return KERR_IO;
    }
    j->queue = pvr_ctx_queue(j->ctx, j->type);
    if (!pvr_cccb_can_fit(&j->queue->ring, pvr_sched_job_bytes(j))) {
        return KERR_2BIG;
    }
    j->done = sync_fence_create(false);
    if (j->done == NULL) {
        return KERR_NOMEM;
    }
    sync_fence_set_owner(j->done, j);
    return KERR_OK;
}

static int fill_job(const struct batch *b, struct pvr_job *j, const struct job_args *a) {
    const struct kind *k = kind_of(a->type);
    int rc;
    j->ctx = pvr_ctx_get(b->client, a->context);
    if (a->target != 0) {
        j->target = pvr_target_get(b->client, a->target, a->target_index);
    }
    if (j->ctx == NULL || k == NULL || (a->flags & ~k->flags) != 0 || j->ctx->type != k->context ||
        (j->target == NULL) != (k->context != PVR_CTX_RENDER)) {
        return KERR_INVAL;
    }
    rc = make_command(j, a, k);
    return rc != KERR_OK ? rc : fit_in(j);
}

static int make_job(const struct batch *b, const struct job_args *a, struct pvr_job **out) {
    static uint32_t ids;
    bool draws = a->type == PVR_JOB_GEOMETRY || a->type == PVR_JOB_FRAGMENT;
    struct pvr_job *j;
    int rc;
    if (a->stream == 0 || a->stream_bytes == 0 || (!draws && (a->target != 0 || a->target_index != 0))) {
        return KERR_INVAL;
    }
    j = kzalloc(sizeof *j);
    if (j == NULL) {
        return KERR_NOMEM;
    }
    j->id = ++ids;
    j->type = (enum pvr_job_type)a->type;
    rc = fill_job(b, j, a);
    if (rc != KERR_OK) {
        pvr_job_free(j);
        return rc;
    }
    *out = j;
    return KERR_OK;
}

static int make_jobs(struct batch *b) {
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < b->count; i++) {
        rc = make_job(b, &b->args[i], &b->of[i].job);
        rc = rc != KERR_OK ? rc
                           : pvr_uobj_get_list((void **)&b->of[i].ops, &b->args[i].sync_ops, sizeof(struct sync_op),
                                               sizeof(struct sync_op), JOBS_MAX);
        b->of[i].count = b->args[i].sync_ops.count;
    }
    return rc;
}

/* ── what it waits for and signals ──────────────────────────────────────── */

static bool op_ok(const struct sync_op *op) {
    uint32_t type = op->flags & SYNC_TYPE;
    return (op->flags & ~(SYNC_TYPE | SYNC_SIGNAL)) == 0 &&
           (type == SYNC_TIMELINE || (type == SYNC_BINARY && op->point == 0));
}

static struct signal *find_signal(const struct batch *b, const struct sync_op *op) {
    struct signal *s = b->signals;
    while (s != NULL && (s->handle != op->handle || s->point != op->point)) {
        s = s->next;
    }
    return s;
}

static int add_signal(struct batch *b, const struct sync_op *op) {
    struct syncobj *obj = handles_find(&b->client->syncobjs, op->handle);
    struct signal *s;
    if (obj == NULL) {
        return KERR_INVAL;
    }
    s = kzalloc(sizeof *s);
    if (s == NULL) {
        return KERR_NOMEM;
    }
    *s = (struct signal){.handle = op->handle, .point = op->point, .obj = syncobj_get(obj), .next = b->signals};
    (void)syncobj_find(obj, op->point, &s->fence); /* none yet is fine */
    b->signals = s;
    return KERR_OK;
}

/* A fence of an earlier job of this request, or what the object holds. */
static int wait_for(const struct batch *b, struct pvr_job *j, const struct sync_op *op) {
    const struct signal *s = find_signal(b, op);
    struct sync_fence *f = NULL;
    struct syncobj *obj;
    int rc;
    if (s != NULL) {
        return s->fence == NULL ? KERR_INVAL : pvr_sched_wait_for(j, s->fence);
    }
    obj = handles_find(&b->client->syncobjs, op->handle);
    rc = obj == NULL ? KERR_NOENT : syncobj_find(obj, op->point, &f);
    if (rc == KERR_OK && f != NULL) {
        rc = pvr_sched_wait_for(j, f);
    }
    sync_fence_put(f);
    return rc;
}

/* Every operation of one kind, checked first. */
static int each_op(struct batch *b, const struct one *o, bool signals) {
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < o->count; i++) {
        const struct sync_op *op = &o->ops[i];
        if (((op->flags & SYNC_SIGNAL) != 0) != signals) {
            continue;
        }
        if (!op_ok(op)) {
            return KERR_INVAL;
        }
        if (!signals) {
            rc = wait_for(b, o->job, op);
        } else if (find_signal(b, op) == NULL) {
            rc = add_signal(b, op);
        }
    }
    return rc;
}

/* Who sorts into a picture waits for who sorted into it and who paints from
 * it; who paints, only for the first. Programs need not say so. */
static int wait_for_the_target(struct pvr_job *j) {
    int rc;
    if (j->target == NULL) {
        return KERR_OK;
    }
    rc = j->target->sorted == NULL ? KERR_OK : pvr_sched_wait_for(j, j->target->sorted);
    if (rc == KERR_OK && j->type == PVR_JOB_GEOMETRY && j->target->painted != NULL) {
        rc = pvr_sched_wait_for(j, j->target->painted);
    }
    return rc;
}

static void mark_the_target(const struct pvr_job *j) {
    struct sync_fence **last;
    if (j->target != NULL) {
        last = j->type == PVR_JOB_GEOMETRY ? &j->target->sorted : &j->target->painted;
        sync_fence_put(*last);
        *last = sync_fence_get(j->done);
    }
}

/* From here on the job is what its signals stand for. */
static void promise(const struct batch *b, const struct one *o) {
    for (uint32_t i = 0; i < o->count; i++) {
        struct signal *s = (o->ops[i].flags & SYNC_SIGNAL) != 0 ? find_signal(b, &o->ops[i]) : NULL;
        if (s != NULL) {
            sync_fence_put(s->fence);
            s->fence = sync_fence_get(o->job->done);
        }
    }
}

static int connect(struct batch *b) {
    for (uint32_t i = 0; i < b->count; i++) {
        int rc = each_op(b, &b->of[i], true);
        rc = rc != KERR_OK ? rc : each_op(b, &b->of[i], false);
        rc = rc != KERR_OK ? rc : wait_for_the_target(b->of[i].job);
        if (rc != KERR_OK) {
            return rc;
        }
        promise(b, &b->of[i]);
    }
    return KERR_OK;
}

/* Nothing can fail any more, but a timeline without memory for its point: then
 * it gets the fence alone, so that nobody waits for ever. */
static void let_go(struct batch *b) {
    for (uint32_t i = 0; i + 1u < b->count; i++) {
        pvr_sched_pair(b->of[i].job, b->of[i + 1u].job);
    }
    for (uint32_t i = 0; i < b->count; i++) {
        mark_the_target(b->of[i].job);
        pvr_sched_push(b->of[i].job);
        b->of[i].job = NULL;
    }
    for (struct signal *s = b->signals; s != NULL; s = s->next) {
        if (s->point == 0 || syncobj_add_point(s->obj, s->fence, s->point) != KERR_OK) {
            syncobj_replace(s->obj, s->fence);
        }
    }
    pvr_sched_run();
}

/* ── the request ────────────────────────────────────────────────────────── */

static void free_batch(struct batch *b) {
    for (uint32_t i = 0; b->of != NULL && i < b->count; i++) {
        if (b->of[i].job != NULL) {
            pvr_job_free(b->of[i].job);
        }
        kfree(b->of[i].ops);
    }
    while (b->signals != NULL) {
        struct signal *s = b->signals;
        b->signals = s->next;
        syncobj_put(s->obj);
        sync_fence_put(s->fence);
        kfree(s);
    }
    kfree(b->of);
    kfree(b->args);
}

/* Copying what the program sent may sleep; from `connect` on nothing does, so
 * that the fences are what they are when they are looked at. */
static int take(struct batch *b, const struct pvr_uobj_list *jobs) {
    int rc = pvr_uobj_get_list((void **)&b->args, jobs, sizeof(struct job_args), sizeof(struct job_args), JOBS_MAX);
    if (rc != KERR_OK) {
        return rc;
    }
    b->of = kzalloc(b->count * (uint32_t)sizeof *b->of);
    rc = b->of == NULL ? KERR_NOMEM : make_jobs(b);
    rc = rc != KERR_OK ? rc : connect(b);
    if (rc == KERR_OK) {
        let_go(b);
    }
    return rc;
}

static int32_t submit(struct drm_client *c, void *data) {
    const struct pvr_uobj_list *jobs = data;
    struct batch b = {.client = c, .count = jobs->count};
    int rc;
    if (!pvr_gpu()->up) {
        return KERR_IO;
    }
    if (jobs->count == 0) {
        return KERR_INVAL;
    }
    sched_hold(1);
    rc = take(&b, jobs);
    free_batch(&b);
    sched_hold(-1);
    return rc;
}

const struct drm_request *pvr_submit_request(uint32_t nr) {
    static const struct drm_request request = {DRM_IOW(0x4d, struct pvr_uobj_list), true, submit};
    return nr == 0x4du ? &request : NULL;
}
