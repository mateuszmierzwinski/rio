/* pvr_ctx — see pvr_ctx.h. */
#include "kernel/pvr_ctx.h"

#include <stddef.h>

#include "core/caps.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "drivers/pvr/pvr_gpu.h"
#include "kernel/mem.h"
#include "kernel/pvr_sched.h"
#include "kernel/pvr_uobj.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "arch/riscv/timer.h"
#include "lib/kfmt.h"
#include "pvr_stream_defs.h"

/* The firmware ends a job that runs for longer. Linux gives 30 s; here it is
 * 3 s, because of what a job that hangs the hardware does meanwhile: nothing
 * on the GPU ends for any program, the desktop included, and when the
 * firmware acts it throws out every queued job of every context (2026-12-30:
 * one frame of a game stood the desktop still for 30 s and 524 jobs went
 * with it). The slowest honest job measured on this board is 139 ms; a
 * frame that needs 3 s is not one anybody is waiting for. */
#define DEADLINE_MS 3000u

struct create_args {
    uint32_t type, flags;
    int32_t priority;
    uint32_t handle;
    uint64_t state;
    uint32_t state_bytes, vm;
    uint64_t call_stack;
};

struct destroy_args {
    uint32_t handle, pad;
};

static struct pvr_ctx *all;

/* ── queues ─────────────────────────────────────────────────────────────── */

static void fill_ring(void *cpu, void *self) {
    struct pvr_queue *q = self;
    pvr_cccb_init(&q->ring, cpu, q->ring_bytes.mem.cpu, PVR_CCCB_BYTES);
}

static void fill_state(void *cpu, void *self) {
    const struct pvr_queue *q = self;
    if (q->type == PVR_JOB_GEOMETRY) {
        struct rogue_fwif_geom_ctx_state *s = cpu;
        s->geom_core[0].geom_reg_vdm_call_stack_pointer_init = q->call_stack;
    }
}

static void fill_timeline(void *cpu, void *self) {
    const struct pvr_queue *q = self;
    *(volatile uint32_t *)cpu = q->done;
}

/* Of a queue of fragments: a word for each place where the hardware keeps
 * depth when it is switched away. */
static uint32_t state_bytes(enum pvr_job_type type) {
    const struct pvr_device_features *f = &pvr_gpu()->core.features;
    uint32_t stores = (uint32_t)f->num_isp_ipp_pipes;
    switch (type) {
    case PVR_JOB_GEOMETRY:
        return sizeof(struct rogue_fwif_geom_ctx_state);
    case PVR_JOB_COMPUTE:
        return sizeof(struct rogue_fwif_compute_ctx_state);
    case PVR_JOB_FRAGMENT:
        if (f->has_xe_memory_hierarchy) {
            stores = (uint32_t)f->num_raster_pipes *
                     (f->has_gpu_multicore_support ? 1u + (uint32_t)f->xpu_max_slaves : 1u);
        }
        break;
    default:
        stores = f->has_xe_memory_hierarchy ? 1u : stores;
    }
    return (uint32_t)(offsetof(struct rogue_fwif_frag_ctx_state, frag_reg_isp_store) + stores * sizeof(uint32_t));
}

static void free_queue(struct pvr_queue *q) {
    struct pvr_fw *fw = &pvr_gpu()->fw;
    pvr_sched_remove_queue(q);
    pvr_fw_object_free(fw, &q->timeline);
    pvr_fw_object_free(fw, &q->state);
    pvr_fw_object_free(fw, &q->ring_bytes);
    pvr_fw_object_free(fw, &q->ring_ctl);
}

static int make_queue(struct pvr_ctx *x, enum pvr_job_type type, uint32_t offset, uint64_t call_stack) {
    struct pvr_queue *q = &x->queue[x->queues++];
    struct pvr_fw *fw = &pvr_gpu()->fw;
    int rc;
    *q = (struct pvr_queue){.ctx = x, .type = type, .offset = offset, .call_stack = call_stack};
    q->ring_ctl.self = q->state.self = q->timeline.self = q;
    q->state.fill = fill_state;
    q->timeline.fill = fill_timeline;
    rc = pvr_fw_object_make(fw, "pvr_ring_ctl", sizeof(struct rogue_fwif_cccb_ctl), &q->ring_ctl);
    rc = rc != KERR_OK ? rc : pvr_fw_object_make(fw, "pvr_ring", PVR_CCCB_BYTES, &q->ring_bytes);
    rc = rc != KERR_OK ? rc : pvr_fw_object_make(fw, "pvr_queue_state", state_bytes(type), &q->state);
    rc = rc != KERR_OK ? rc : pvr_fw_object_make(fw, "pvr_timeline", sizeof(uint32_t), &q->timeline);
    if (rc != KERR_OK) {
        return rc;
    }
    q->ring_ctl.fill = fill_ring; /* now that the ring is there too */
    fill_ring(q->ring_ctl.mem.cpu, q);
    pvr_sched_add_queue(q);
    return KERR_OK;
}

static int make_queues(struct pvr_ctx *x, uint64_t call_stack) {
    int rc;
    switch (x->type) {
    case PVR_CTX_COMPUTE:
        return make_queue(x, PVR_JOB_COMPUTE, offsetof(struct rogue_fwif_fwcomputecontext, cdm_context), 0);
    case PVR_CTX_TRANSFER:
        return make_queue(x, PVR_JOB_TRANSFER, offsetof(struct rogue_fwif_fwtransfercontext, tq_context), 0);
    default:
        rc = make_queue(x, PVR_JOB_GEOMETRY, offsetof(struct rogue_fwif_fwrendercontext, geom_context), call_stack);
        return rc != KERR_OK ? rc
                             : make_queue(x, PVR_JOB_FRAGMENT,
                                          offsetof(struct rogue_fwif_fwrendercontext, frag_context), call_stack);
    }
}

struct pvr_queue *pvr_ctx_queue(struct pvr_ctx *x, enum pvr_job_type type) {
    for (uint32_t i = 0; i < x->queues; i++) {
        if (x->queue[i].type == type) {
            return &x->queue[i];
        }
    }
    return NULL;
}

/* ── what the firmware is told ──────────────────────────────────────────── */

static uint32_t data_master(enum pvr_job_type type) {
    return type == PVR_JOB_GEOMETRY ? PVR_FWIF_DM_GEOM : type == PVR_JOB_COMPUTE ? PVR_FWIF_DM_CDM : PVR_FWIF_DM_FRAG;
}

static void tell_of_queue(const struct pvr_queue *q) {
    const struct pvr_ctx *x = q->ctx;
    struct rogue_fwif_fwcommoncontext *t = (void *)((uint8_t *)x->told + q->offset);
    t->ccbctl_fw_addr = q->ring_ctl.address;
    t->ccb_fw_addr = q->ring_bytes.address;
    t->dm = data_master(q->type);
    t->priority = x->priority;
    t->max_deadline_ms = DEADLINE_MS;
    t->pid = x->pid;
    t->server_common_context_id = x->id;
    t->fw_mem_context_fw_addr = x->vm->firmware.address;
    t->context_state_addr = q->state.address;
}

/* What a program sends of registers that are set at each switch to the
 * context. A context for copying has none. */
static int tell_of_state(const struct pvr_ctx *x, const struct create_args *a) {
    const struct pvr_stream_cmd_defs *defs = &pvr_static_render_context_state_stream;
    void *stream = NULL, *to;
    int rc;
    if ((x->type == PVR_CTX_TRANSFER) != (a->state_bytes == 0)) {
        return KERR_INVAL;
    }
    if (x->type == PVR_CTX_TRANSFER) {
        return KERR_OK;
    }
    to = &((struct rogue_fwif_fwrendercontext *)x->told)->static_render_context_state.ctxswitch_regs[0];
    if (x->type == PVR_CTX_COMPUTE) {
        defs = &pvr_static_compute_context_state_stream;
        to = &((struct rogue_fwif_fwcomputecontext *)x->told)->static_compute_context_state.ctxswitch_regs;
    }
    rc = pvr_uobj_copy(&stream, a->state, a->state_bytes);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = pvr_stream_process(&pvr_gpu()->core, defs, stream, a->state_bytes, to);
    kfree(stream);
    return rc == 0 ? KERR_OK : KERR_INVAL;
}

static void fill_context(void *cpu, void *self) {
    const struct pvr_ctx *x = self;
    const uint32_t *from = x->told;
    for (uint32_t i = 0; i < x->told_bytes / sizeof *from; i++) {
        ((volatile uint32_t *)cpu)[i] = from[i];
    }
}

/* ── their lives ────────────────────────────────────────────────────────── */

static uint32_t told_bytes(uint32_t type) {
    static const uint32_t bytes[] = {
        [PVR_CTX_RENDER] = sizeof(struct rogue_fwif_fwrendercontext),
        [PVR_CTX_COMPUTE] = sizeof(struct rogue_fwif_fwcomputecontext),
        [PVR_CTX_TRANSFER] = sizeof(struct rogue_fwif_fwtransfercontext),
    };
    return type < sizeof bytes / sizeof bytes[0] ? bytes[type] : 0;
}

static int priority_of(int32_t asked, uint32_t *out) {
    switch (asked) {
    case -512:
        *out = 0;
        return KERR_OK;
    case 0:
        *out = 1;
        return KERR_OK;
    case 512:
        *out = 2;
        return uspace_capable(CAP_SYS_NICE) ? KERR_OK : KERR_ACCES;
    default:
        return KERR_INVAL;
    }
}

static void free_context(struct pvr_ctx *x) {
    for (uint32_t i = x->queues; i > 0; i--) {
        free_queue(&x->queue[i - 1u]);
    }
    pvr_fw_object_free(&pvr_gpu()->fw, &x->firmware);
    kfree(x->told);
    if (x->vm != NULL) {
        pvr_vmctx_put(x->vm);
    }
    kfree(x);
}

/* All but its object with the firmware, which names the queues' objects. */
static int fill_in(struct pvr_ctx *x, const struct create_args *a) {
    int rc;
    x->type = (enum pvr_ctx_type)a->type;
    x->told_bytes = told_bytes(a->type);
    x->told = kzalloc(x->told_bytes);
    if (x->told == NULL || (x->type != PVR_CTX_RENDER && a->call_stack != 0)) {
        return x->told == NULL ? KERR_NOMEM : KERR_INVAL;
    }
    rc = make_queues(x, a->call_stack);
    for (uint32_t i = 0; rc == KERR_OK && i < x->queues; i++) {
        tell_of_queue(&x->queue[i]);
    }
    return rc != KERR_OK ? rc : tell_of_state(x, a);
}

static int make(const struct drm_client *c, const struct create_args *a, struct pvr_ctx **out) {
    static uint32_t ids;
    struct pvr_ctx *x = kzalloc(sizeof *x);
    int rc = x == NULL ? KERR_NOMEM : priority_of(a->priority, &x->priority);
    if (rc != KERR_OK) {
        kfree(x);
        return rc;
    }
    x->id = ++ids;
    x->refs = 1;
    x->pid = uspace_current()->pid;
    x->vm = pvr_vmctx_get(c, a->vm);
    rc = x->vm == NULL ? KERR_INVAL : fill_in(x, a);
    x->firmware.fill = fill_context;
    x->firmware.self = x;
    rc = rc != KERR_OK ? rc : pvr_fw_object_make(&pvr_gpu()->fw, "pvr_context", x->told_bytes, &x->firmware);
    if (rc != KERR_OK) {
        free_context(x);
        return rc;
    }
    *out = x;
    return KERR_OK;
}

static void destroy(struct pvr_ctx *x) {
    struct pvr_ctx **link = &all;
    sched_hold(1);
    while (*link != x) {
        link = &(*link)->next;
    }
    *link = x->next;
    for (uint32_t i = 0; i < x->queues; i++) {
        pvr_gpu_clean_up(ROGUE_FWIF_CLEANUP_FWCOMMONCONTEXT, x->firmware.address + x->queue[i].offset);
    }
    free_context(x);
    sched_hold(-1);
}

void pvr_ctx_hold(struct pvr_ctx *x) {
    x->refs++;
}

struct pvr_ctx *pvr_ctx_get(const struct drm_client *c, uint32_t handle) {
    struct pvr_ctx *x = handles_find(&c->contexts, handle);
    if (x != NULL) {
        x->refs++;
    }
    return x;
}

void pvr_ctx_put(struct pvr_ctx *x) {
    if (--x->refs == 0) {
        destroy(x);
    }
}

/* ── requests ───────────────────────────────────────────────────────────── */

static int32_t create(struct drm_client *c, void *data) {
    struct create_args *a = data;
    struct pvr_ctx *x = NULL;
    int rc;
    if (!pvr_gpu()->up) {
        return KERR_IO;
    }
    if (a->flags != 0 || told_bytes(a->type) == 0) {
        return KERR_INVAL;
    }
    sched_hold(1);
    rc = make(c, a, &x);
    sched_hold(-1);
    if (rc != KERR_OK) {
        return rc;
    }
    x->next = all;
    all = x;
    a->handle = handles_add(&c->contexts, x);
    if (a->handle == 0) {
        pvr_ctx_put(x);
        return KERR_NOSPC;
    }
    return KERR_OK;
}

/* Its jobs that wait never run; those that run are waited for by nobody here:
 * they hold the context. */
static void close_one(struct pvr_ctx *x) {
    x->closed = true;
    pvr_sched_cancel(x);
    pvr_ctx_put(x);
}

static int32_t destroy_one(struct drm_client *c, void *data) {
    const struct destroy_args *a = data;
    struct pvr_ctx *x = a->pad != 0 ? NULL : handles_remove(&c->contexts, a->handle);
    if (x == NULL) {
        return KERR_INVAL;
    }
    close_one(x);
    return KERR_OK;
}

/* The program is gone. A job of it that never ends would keep the GPU from all
 * others until the firmware ends it, which takes half a minute. */
static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    struct pvr_ctx *x = obj;
    (void)handles_remove(ctx, handle);
    if (pvr_sched_is_running(x)) {
        pvr_vmctx_unmap_all(x->vm);
    }
    close_one(x);
    return true;
}

void pvr_ctx_drop_all(struct drm_client *c) {
    (void)handles_each(&c->contexts, drop_one, &c->contexts);
}

const struct drm_request *pvr_ctx_request(uint32_t nr) {
    static const struct drm_request create_it = {DRM_IOWR(0x47, struct create_args), true, create};
    static const struct drm_request destroy_it = {DRM_IOW(0x48, struct destroy_args), true, destroy_one};
    return nr == 0x47u ? &create_it : nr == 0x48u ? &destroy_it : NULL;
}

/* ── what the firmware ended ────────────────────────────────────────────── */

static const char *reason_of(uint32_t reason) {
    switch (reason) {
    case ROGUE_CONTEXT_RESET_REASON_GUILTY_LOCKUP:
        return "it hung the GPU";
    case ROGUE_CONTEXT_RESET_REASON_INNOCENT_LOCKUP:
        return "another hung the GPU";
    case ROGUE_CONTEXT_RESET_REASON_GUILTY_OVERRUNING:
        return "it ran for too long";
    case ROGUE_CONTEXT_RESET_REASON_INNOCENT_OVERRUNING:
        return "another ran for too long";
    default:
        return "for a reason of the firmware's";
    }
}

static const char *master_name(uint32_t dm) {
    switch (dm) {
    case PVR_FWIF_DM_GEOM:
        return "geometry";
    case PVR_FWIF_DM_FRAG:
        return "fragment or transfer";
    case PVR_FWIF_DM_CDM:
        return "compute";
    default:
        return "other";
    }
}

/* The jobs the firmware ended: how many since boot, and the last one. */
#define ENDED_WHERE 160u
#define ENDED_BURST_NS 1000000000ull /* causes closer than this are one event: its first is the one to keep */

struct ended_job {
    uint64_t ns;
    uint32_t dm, job, ctx, pid, reason;
    bool fault;
    char where[ENDED_WHERE]; /* the address it faulted at against its mappings; "" without a fault */
};
static struct {
    uint64_t n, guilty_n, events, guilty_last_ns;
    struct ended_job last, guilty; /* the last of all, and the first cause of the latest event */
} ended;

/* Whether the firmware names the job itself as the cause, not a bystander. */
static bool is_guilty(uint32_t reason) {
    return reason == ROGUE_CONTEXT_RESET_REASON_GUILTY_LOCKUP || reason == ROGUE_CONTEXT_RESET_REASON_GUILTY_OVERRUNING;
}

/* One ended job as text: its kind, context, process, when and why. */
static uint32_t ended_job_text(const struct ended_job *e, char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "a %s job (%u) of context %u, process %u, %llu s after boot: %s (%u)%s%s",
                                   master_name(e->dm), e->job, e->ctx, e->pid, (unsigned long long)(e->ns / 1000000000ull),
                                   reason_of(e->reason), e->reason, e->fault ? ", at GPU address " : "", e->where);
}

uint32_t pvr_ctx_ended_text(char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "ended_by_firmware: %llu jobs, %llu of them named the cause, in %llu events\n",
                                          (unsigned long long)ended.n, (unsigned long long)ended.guilty_n,
                                          (unsigned long long)ended.events);
    if (ended.n != 0 && at < room) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "ended_last: ");
        at += at < room ? ended_job_text(&ended.last, out + at, room - at) : 0u;
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "\n") : 0u;
    }
    if (ended.guilty_n != 0 && at < room) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "ended_cause: ");
        at += at < room ? ended_job_text(&ended.guilty, out + at, room - at) : 0u;
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "\n") : 0u;
    }
    return at < room ? at : room;
}

/* The ended job kept for pvr_ctx_ended_text. Of a run of causes within a
 * second (a hang takes the program's queued jobs with it, each named a
 * cause), the first is kept: it is the one that hung. */
static void note_ended(const struct rogue_fwif_fwccb_cmd_context_reset_data *d, const struct pvr_ctx *x, bool fault) {
    struct ended_job e = {timer_ns(), d->dm, d->reset_job_ref, d->server_common_context_id, x == NULL ? 0 : x->pid,
                          d->reset_reason, fault, ""};
    if (fault && x != NULL) {
        (void)pvr_vmctx_fault_text(x->vm, d->fault_address, e.where, sizeof e.where);
    }
    ended.n++, ended.last = e;
    if (is_guilty(d->reset_reason)) {
        if (ended.guilty_n == 0 || e.ns - ended.guilty_last_ns > ENDED_BURST_NS) {
            ended.guilty = e, ended.events++;
        }
        ended.guilty_n++, ended.guilty_last_ns = e.ns;
    }
}

bool pvr_ctx_say_reset(const struct rogue_fwif_fwccb_cmd_context_reset_data *d) {
    bool fault = (d->flags & ROGUE_FWIF_FWCCB_CMD_CONTEXT_RESET_FLAG_PF) != 0;
    const struct pvr_ctx *x = all;
    while (x != NULL && x->id != d->server_common_context_id) {
        x = x->next;
    }
    note_ended(d, x, fault);
    kprintf("pvr: the firmware ended %s job %u of context %u, process %u: %s (%u)\n", master_name(d->dm),
            d->reset_job_ref, d->server_common_context_id, x == NULL ? 0 : x->pid, reason_of(d->reset_reason),
            d->reset_reason);
    if (fault && x != NULL) {
        pvr_vmctx_say_fault(x->vm, d->fault_address);
    } else if (fault) {
        kprintf("pvr: it used GPU address 0x%llx\n", (unsigned long long)d->fault_address);
    }
    return fault;
}

/* ── the debugger ───────────────────────────────────────────────────────── */

static void say_queue(const struct pvr_queue *q) {
    static const char *const types[PVR_JOB_TYPES] = {"geometry", "fragment", "compute", "transfer"};
    char line[240];
    (void)kfmt_snprintf(line, sizeof line,
                        "queue ctx=%u type=%s given=%u done=%u timeline=%u write=%u read=%u dep=%u at=0x%x\n",
                        q->ctx->id, types[q->type], q->given, q->done, *(volatile uint32_t *)q->timeline.mem.cpu,
                        q->ring.write, q->ring.ctl->read_offset, q->ring.ctl->dep_offset,
                        q->ctx->firmware.address + q->offset);
    kdl_io_puts(line);
    for (const struct pvr_job *j = q->first; j != NULL; j = j->next) {
        uint32_t deps = 0;
        for (const struct pvr_dep *d = j->deps; d != NULL; d = d->next) {
            deps += sync_fence_signalled(d->fence) ? 0 : 1u;
        }
        (void)kfmt_snprintf(line, sizeof line, "job ctx=%u id=%u state=%u number=%u command=0x%x waits_for=%u\n",
                            q->ctx->id, j->id, (uint32_t)j->state, j->number, j->command, deps);
        kdl_io_puts(line);
    }
}

static int cmd_ctx(int argc, char **argv, void *ctx) {
    char line[160];
    (void)argc;
    (void)argv;
    (void)ctx;
    for (const struct pvr_ctx *x = all; x != NULL; x = x->next) {
        (void)kfmt_snprintf(line, sizeof line,
                            "ctx id=%u type=%u priority=%u holders=%u closed=%u faulty=%u vm=%u firmware=0x%x\n", x->id,
                            (uint32_t)x->type, x->priority, x->refs, x->closed ? 1u : 0u, x->faulty ? 1u : 0u,
                            x->vm->id, x->firmware.address);
        kdl_io_puts(line);
        for (uint32_t i = 0; i < x->queues; i++) {
            say_queue(&x->queue[i]);
        }
    }
    return 0;
}

void pvr_ctx_install_commands(void) {
    (void)kdl_add_command("pvr_ctx", "the GPU's contexts, their queues and jobs", cmd_ctx, NULL);
}
