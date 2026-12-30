/* pvr_sched — see pvr_sched.h. */
#include "kernel/pvr_sched.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_regs.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "lib/kfmt.h"
#include "pvr_rogue_fwif_client.h"

#define WAITS_IN_ONE ROGUE_FWIF_CCB_CMD_MAX_UFOS
#define THREAD_PRIORITY 49u /* just under the interrupt's */

static struct pvr_queue *queues;
static struct pvr_job *finished; /* their fences are signalled; their holds are not given back */
static uint32_t running;
static uint64_t progress_ns; /* when a job was last done, or the first one given */
static bool look; /* for the thread */

/* ── jobs ───────────────────────────────────────────────────────────────── */

static void free_deps(struct pvr_job *j) {
    while (j->deps != NULL) {
        struct pvr_dep *d = j->deps;
        j->deps = d->next;
        sync_fence_put(d->fence);
        if (d->holds != NULL) {
            pvr_ctx_put(d->holds);
        }
        kfree(d);
    }
}

void pvr_job_free(struct pvr_job *j) {
    if (j->done != NULL) {
        sync_fence_signal(j->done); /* nobody else will */
    }
    free_deps(j);
    sync_fence_put(j->done);
    if (j->target != NULL) {
        pvr_target_put(j->target);
    }
    if (j->ctx != NULL) {
        pvr_ctx_put(j->ctx);
    }
    kfree(j->data);
    kfree(j);
}

int pvr_sched_wait_for(struct pvr_job *j, struct sync_fence *f) {
    static struct sync_fence *leaves[SYNC_LEAVES_MAX]; /* too much for a stack; the lock is held */
    int n = sync_fence_leaves(f, leaves), rc = n < 0 ? KERR_NOMEM : KERR_OK;
    for (int i = 0; i < n; i++) {
        struct pvr_dep *d = rc != KERR_OK ? NULL : kzalloc(sizeof *d);
        if (d == NULL) {
            sync_fence_put(leaves[i]);
            rc = KERR_NOMEM;
            continue;
        }
        d->fence = leaves[i];
        d->next = j->deps;
        j->deps = d;
    }
    return rc;
}

void pvr_sched_pair(struct pvr_job *geometry, struct pvr_job *fragments) {
    bool waits = false;
    for (const struct pvr_dep *d = fragments->deps; d != NULL; d = d->next) {
        waits = waits || d->fence == geometry->done;
    }
    if (waits && geometry->type == PVR_JOB_GEOMETRY && fragments->type == PVR_JOB_FRAGMENT &&
        geometry->ctx == fragments->ctx && geometry->target == fragments->target) {
        geometry->pair = fragments;
        fragments->pair = geometry;
    }
}

/* Who does that one, if the GPU does it and is not done. */
static struct pvr_job *job_of(const struct pvr_dep *d) {
    return sync_fence_owner(d->fence);
}

static void queue_up(struct pvr_job **list, struct pvr_job *j) {
    while (*list != NULL) {
        list = &(*list)->next;
    }
    j->next = NULL;
    *list = j;
}

void pvr_sched_progress(void) {
    progress_ns = timer_ns();
}

/* ── done ───────────────────────────────────────────────────────────────── */

/* How long jobs were with the firmware, by kind (pvr_sched_times). */
#define JOB_KINDS 4u
static struct {
    uint64_t n, total_ns, worst_ns;
} times[JOB_KINDS];
static struct {
    uint64_t n, total_ns, worst_ns;
} painting; /* a fragment job, from its geometry's end (or its own start) to its end */
static uint64_t geometry_ended_ns;
/* Jobs the firmware never finished (pvr_sched_lost): how many since boot,
 * and the last one, so that a program's "the GPU did not finish the frame"
 * can be matched to what the kernel saw (2026-12-30: two were lost and
 * nothing but a 30 s "worst" in the times said so). */
static struct {
    uint64_t n, last_ns;
    uint32_t last_job, last_ctx, last_kind;
} lost;

/* The GPU's own timer (it counts once every 256 of the core's clocks),
 * read when a job ends: the first and the last reading since the figures
 * were started anew give **the rate the core really runs at**, whatever the
 * clock tree says.
 *
 * **Only from a GPU that is up, awake and not being started anew.** A job
 * also "ends" when a restart gives up what was in flight, and by then the
 * GPU's power is off: a register read from it is never answered, and the
 * bus stops for every hart with it, the console included. A restart with
 * jobs in flight took the whole machine down that way (2026-12-27); one
 * with none in flight had nothing to end, and passed every test. */
#define GPU_TIMER 0x0160u
#define GPU_TIMER_VALUE 0x0000ffffffffffffull
#define GPU_TIMER_CLOCKS 256u
static struct {
    uint64_t first, first_ns, last, last_ns;
} core_clock;

static void read_the_gpus_timer(uint64_t now) {
    const struct pvr_gpu *g = pvr_gpu();
    uint64_t t;
    if (!g->up || g->asleep || g->busy) {
        return;
    }
    t = pvr_read64(GPU_TIMER) & GPU_TIMER_VALUE;
    if (core_clock.first_ns == 0 || t < core_clock.last) { /* the first, or the GPU slept and its timer began again */
        core_clock.first = t, core_clock.first_ns = now;
    }
    core_clock.last = t, core_clock.last_ns = now;
}

static void time_it(const struct pvr_job *j) {
    uint64_t now = timer_ns(), took = now - j->given_ns, since;
    uint32_t kind = (uint32_t)j->type < JOB_KINDS ? (uint32_t)j->type : JOB_KINDS - 1u;
    times[kind].n++, times[kind].total_ns += took;
    times[kind].worst_ns = took > times[kind].worst_ns ? took : times[kind].worst_ns;
    read_the_gpus_timer(now);
    if (j->type == PVR_JOB_GEOMETRY) {
        geometry_ended_ns = now;
    } else if (j->type == PVR_JOB_FRAGMENT) {
        since = now - (geometry_ended_ns > j->given_ns ? geometry_ended_ns : j->given_ns);
        painting.n++, painting.total_ns += since;
        painting.worst_ns = since > painting.worst_ns ? since : painting.worst_ns;
    }
}

/* The lost jobs as a line of pvr_sched_times: the count, and for the last
 * one its kind, its context and when (seconds since boot). Not reset with
 * the times: a loss is news until the next boot. */
static uint32_t lost_line(char *out, uint32_t room) {
    static const char *const names[JOB_KINDS] = {"geometry", "fragment", "compute", "transfer"};
    if (lost.n == 0) {
        return (uint32_t)kfmt_snprintf(out, room, "lost: 0 jobs\n");
    }
    return (uint32_t)kfmt_snprintf(out, room, "lost: %llu jobs; the last a %s job (%u) of context %u, %llu s after boot\n",
                                   (unsigned long long)lost.n, names[lost.last_kind], lost.last_job, lost.last_ctx,
                                   (unsigned long long)(lost.last_ns / 1000000000ull));
}

uint32_t pvr_sched_times(char *out, uint32_t room) {
    static const char *const names[JOB_KINDS] = {"geometry", "fragment", "compute", "transfer"};
    size_t at = 0;
    for (uint32_t k = 0; k < JOB_KINDS && at < room; k++) {
        at += kfmt_snprintf(out + at, room - at, "%s: %llu jobs, %llu us in all, avg %llu us, worst %llu us\n", names[k],
                            (unsigned long long)times[k].n, (unsigned long long)(times[k].total_ns / 1000u),
                            (unsigned long long)(times[k].n != 0 ? times[k].total_ns / times[k].n / 1000u : 0u),
                            (unsigned long long)(times[k].worst_ns / 1000u));
    }
    if (at < room) {
        at += kfmt_snprintf(out + at, room - at, "painting_after_geometry: %llu jobs, avg %llu us, worst %llu us\n",
                            (unsigned long long)painting.n,
                            (unsigned long long)(painting.n != 0 ? painting.total_ns / painting.n / 1000u : 0u),
                            (unsigned long long)(painting.worst_ns / 1000u));
    }
    if (at < room && core_clock.last_ns > core_clock.first_ns) {
        at += kfmt_snprintf(out + at, room - at, "core_clock_measured: %llu kHz (the GPU's timer over %llu ms)\n",
                            (unsigned long long)((core_clock.last - core_clock.first) * GPU_TIMER_CLOCKS * 1000000ull /
                                                 (core_clock.last_ns - core_clock.first_ns)),
                            (unsigned long long)((core_clock.last_ns - core_clock.first_ns) / 1000000ull));
    }
    at += at < room ? lost_line(out + at, room - (uint32_t)at) : 0u;
    return at < room ? (uint32_t)at : room;
}

int32_t pvr_sched_times_reset(const char *text, uint32_t n) {
    (void)text;
    for (uint32_t k = 0; k < JOB_KINDS; k++) {
        times[k].n = times[k].total_ns = times[k].worst_ns = 0;
    }
    painting.n = painting.total_ns = painting.worst_ns = 0;
    core_clock.first_ns = core_clock.last_ns = 0;
    return (int32_t)n;
}

/* Whoever waits for j goes on. */
static void end(struct pvr_job *j) {
    if (j->state == PVR_JOB_IN_FIRMWARE) {
        time_it(j);
    }
    if (j->pair != NULL) {
        j->pair->pair = NULL;
        j->pair = NULL;
    }
    j->state = PVR_JOB_DONE;
    sync_fence_signal(j->done);
    queue_up(&finished, j);
}

/* The queue's first job. */
static void finish(struct pvr_queue *q) {
    struct pvr_job *j = q->first;
    q->first = j->next;
    if (j->state == PVR_JOB_IN_FIRMWARE) {
        q->done = j->number;
        running--;
        pvr_sched_progress();
    }
    end(j);
    pvr_sched_look_again();
}

/* Numbers go round: what is done is behind, by less than half the circle. */
static bool is_done(const struct pvr_queue *q, const struct pvr_job *j) {
    uint32_t at = *(volatile uint32_t *)q->timeline.mem.cpu;
    return j->state == PVR_JOB_IN_FIRMWARE && (int32_t)(at - j->number) >= 0;
}

static bool finish_what_is_done(struct pvr_queue *q) {
    bool any = false;
    while (q->first != NULL && is_done(q, q->first)) {
        finish(q);
        any = true;
    }
    return any;
}

/* ── to the firmware ────────────────────────────────────────────────────── */

static uint32_t waits_bytes(uint32_t n) {
    uint32_t rest = n % WAITS_IN_ONE, each = sizeof(struct rogue_fwif_ufo);
    return n / WAITS_IN_ONE * pvr_cccb_command(WAITS_IN_ONE * each) + (rest == 0 ? 0 : pvr_cccb_command(rest * each));
}

static uint32_t bytes_with(const struct pvr_job *j, uint32_t waits) {
    return waits_bytes(waits) + pvr_cccb_command(j->bytes) + waits_bytes(1);
}

uint32_t pvr_sched_job_bytes(const struct pvr_job *j) {
    return bytes_with(j, j->type == PVR_JOB_FRAGMENT ? 1u : 0u);
}

/* Everything that j waits for is done, or the firmware has it, or gets it in
 * the same step. `waits`: for how many the firmware must look. */
static bool is_ready(const struct pvr_job *j, uint32_t *waits) {
    *waits = 0;
    for (const struct pvr_dep *d = j->deps; d != NULL; d = d->next) {
        const struct pvr_job *other = job_of(d);
        if (sync_fence_signalled(d->fence)) {
            continue;
        }
        if (other == NULL || (other->state != PVR_JOB_IN_FIRMWARE && other != j->pair)) {
            return false;
        }
        (*waits)++;
    }
    return true;
}

/* Tells the firmware to wait for the others' numbers, whose contexts stay
 * until j is done: it reads them until then. */
static void put_waits(struct pvr_job *j) {
    struct rogue_fwif_ufo of[WAITS_IN_ONE];
    uint32_t n = 0;
    for (struct pvr_dep *d = j->deps; d != NULL; d = d->next) {
        struct pvr_job *other = job_of(d);
        if (other == NULL) {
            continue;
        }
        d->holds = other->ctx;
        pvr_ctx_hold(d->holds);
        of[n++] = (struct rogue_fwif_ufo){.addr = other->queue->timeline.address, .value = other->number};
        if (n == WAITS_IN_ONE) {
            pvr_cccb_put(&j->queue->ring, ROGUE_FWIF_CCB_CMD_TYPE_FENCE_PR, of, n * (uint32_t)sizeof of[0], 0);
            n = 0;
        }
    }
    if (n != 0) {
        pvr_cccb_put(&j->queue->ring, ROGUE_FWIF_CCB_CMD_TYPE_FENCE_PR, of, n * (uint32_t)sizeof of[0], 0);
    }
}

static void put_job(struct pvr_job *j) {
    struct pvr_queue *q = j->queue;
    struct rogue_fwif_ufo done;
    put_waits(j);
    j->number = ++q->given;
    if (j->type == PVR_JOB_GEOMETRY && j->pair != NULL) {
        /* What fragments wait for that are painted before the sorting is done. */
        ((struct rogue_fwif_cmd_geom *)j->data)->partial_render_geom_frag_fence =
            (struct rogue_fwif_ufo){.addr = q->timeline.address, .value = j->number - 1u};
    }
    pvr_cccb_put(&q->ring, j->command, j->data, j->bytes, j->id);
    done = (struct rogue_fwif_ufo){.addr = q->timeline.address, .value = j->number};
    pvr_cccb_put(&q->ring, ROGUE_FWIF_CCB_CMD_TYPE_UPDATE, &done, sizeof done, 0);
    j->state = PVR_JOB_IN_FIRMWARE;
    j->given_ns = timer_ns();
    if (running++ == 0) {
        pvr_sched_progress();
    }
}

static void tell_of(const struct pvr_job *j, struct rogue_fwif_kccb_cmd_kick_data *k) {
    k->context_fw_addr = j->ctx->firmware.address + j->queue->offset;
    k->client_woff_update = j->queue->ring.write;
    k->client_wrap_mask_update = j->queue->ring.bytes - 1u;
    if (j->target != NULL && !(j->pair != NULL && j->command == ROGUE_FWIF_CCB_CMD_TYPE_FRAG_PR)) {
        k->cleanup_ctl_fw_addr[k->num_cleanup_ctl++] =
            j->target->firmware.address + (uint32_t)offsetof(struct rogue_fwif_hwrtdata, cleanup_state);
    }
}

static struct pvr_job *first_waiting(const struct pvr_queue *q) {
    struct pvr_job *j = q->first;
    while (j != NULL && j->state != PVR_JOB_WAITING) {
        j = j->next;
    }
    return j;
}

/* Whether j is next in its queue, waits for nothing, and fits. */
static bool may_go(const struct pvr_job *j) {
    uint32_t waits;
    return first_waiting(j->queue) == j && is_ready(j, &waits) &&
           pvr_cccb_fits(&j->queue->ring, bytes_with(j, waits));
}

static void give_pair(struct pvr_job *geometry, struct pvr_job *fragments) {
    struct rogue_fwif_kccb_cmd kick = {.cmd_type = ROGUE_FWIF_KCCB_CMD_COMBINED_GEOM_FRAG_KICK};
    put_job(geometry);
    put_job(fragments);
    tell_of(geometry, &kick.cmd_data.combined_geom_frag_cmd_kick_data.geom_cmd_kick_data);
    tell_of(fragments, &kick.cmd_data.combined_geom_frag_cmd_kick_data.frag_cmd_kick_data);
    pvr_gpu_give(&kick);
}

/* Gives the queue's next job to the firmware, if it may go. Of a pair, the
 * geometry takes the fragments along. */
static bool give_one(struct pvr_queue *q) {
    struct rogue_fwif_kccb_cmd kick = {.cmd_type = ROGUE_FWIF_KCCB_CMD_KICK};
    struct pvr_job *j = first_waiting(q);
    if (j == NULL || !pvr_gpu_has_room() || !may_go(j) || (j->pair != NULL && !may_go(j->pair))) {
        return false;
    }
    if (j->pair != NULL) {
        give_pair(j->type == PVR_JOB_GEOMETRY ? j : j->pair, j->type == PVR_JOB_GEOMETRY ? j->pair : j);
        return true;
    }
    put_job(j);
    tell_of(j, &kick.cmd_data.cmd_kick_data);
    pvr_gpu_give(&kick);
    return true;
}

void pvr_sched_run(void) {
    bool any = true;
    while (any) {
        any = false;
        for (struct pvr_queue *q = queues; q != NULL; q = q->next) {
            any = finish_what_is_done(q) || any;
            any = give_one(q) || any;
        }
    }
}

/* ── from outside ───────────────────────────────────────────────────────── */

void pvr_sched_look_again(void) {
    look = true;
    (void)sched_wake_on(&look, 1);
}

void pvr_sched_add_queue(struct pvr_queue *q) {
    q->next = queues;
    queues = q;
}

void pvr_sched_remove_queue(struct pvr_queue *q) {
    struct pvr_queue **link = &queues;
    while (*link != NULL && *link != q) {
        link = &(*link)->next;
    }
    if (*link != NULL) {
        *link = q->next;
    }
}

void pvr_sched_push(struct pvr_job *j) {
    queue_up(&j->queue->first, j);
    if (j->ctx->closed) {
        pvr_sched_cancel(j->ctx);
    }
}

void pvr_sched_cancel(struct pvr_ctx *x) {
    for (uint32_t i = 0; i < x->queues; i++) {
        struct pvr_job **link = &x->queue[i].first, *j;
        while ((j = *link) != NULL) {
            if (j->state != PVR_JOB_WAITING) {
                link = &j->next;
                continue;
            }
            *link = NULL; /* and all behind it, which wait too */
            while (j != NULL) {
                struct pvr_job *next = j->next;
                end(j);
                j = next;
            }
        }
    }
    pvr_sched_look_again();
}

static void note_lost(const struct pvr_job *j, uint32_t ctx) {
    lost.n++, lost.last_ns = timer_ns();
    lost.last_job = j->id, lost.last_ctx = ctx;
    lost.last_kind = (uint32_t)j->type < JOB_KINDS ? (uint32_t)j->type : JOB_KINDS - 1u;
}

void pvr_sched_lost(void) {
    for (struct pvr_queue *q = queues; q != NULL; q = q->next) {
        (void)finish_what_is_done(q);
        while (q->first != NULL && q->first->state == PVR_JOB_IN_FIRMWARE) {
            kprintf("pvr: job %u of context %u is lost\n", q->first->id, q->ctx->id);
            note_lost(q->first, q->ctx->id);
            q->ctx->faulty = true;
            finish(q);
        }
    }
}

uint32_t pvr_sched_running(uint64_t *without_progress_ns) {
    *without_progress_ns = running == 0 ? 0 : timer_ns() - progress_ns;
    return running;
}

bool pvr_sched_is_running(const struct pvr_ctx *x) {
    for (uint32_t i = 0; i < x->queues; i++) {
        if (x->queue[i].first != NULL && x->queue[i].first->state == PVR_JOB_IN_FIRMWARE) {
            return true;
        }
    }
    return false;
}

/* Whether a job could go if the GPU were awake. */
static bool one_is_ready(void) {
    uint32_t waits;
    for (const struct pvr_queue *q = queues; q != NULL; q = q->next) {
        const struct pvr_job *j = first_waiting(q);
        if (j != NULL && is_ready(j, &waits)) {
            return true;
        }
    }
    return false;
}

static void serve(void *arg) {
    (void)arg;
    for (;;) {
        while (!look) {
            (void)sched_wait_on(&look, 0);
        }
        look = false;
        pvr_freelist_serve();
        if (pvr_gpu()->asleep && one_is_ready()) {
            (void)pvr_gpu_wake(); /* KERR_BUSY: whoever is at it looks again after it */
        }
        pvr_sched_run();
        while (finished != NULL) {
            struct pvr_job *j = finished;
            finished = j->next;
            pvr_job_free(j);
        }
    }
}

void pvr_sched_start(void) {
    int rc = sched_start_kernel_thread("pvr_sched", serve, NULL, THREAD_PRIORITY);
    if (rc != KERR_OK) {
        kprintf("pvr: no thread for jobs (rc %d)\n", rc);
    }
}
