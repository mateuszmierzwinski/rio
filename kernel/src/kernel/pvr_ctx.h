/* pvr_ctx — the contexts in which programs run jobs on the GPU (plan C8.1):
 * the requests CREATE_CONTEXT and DESTROY_CONTEXT, with the answers of Linux
 * 7.3.9 (pvr_context.c, pvr_queue.c: GPL-2.0-only OR MIT; read for what they
 * do). A context has an address space and one queue of jobs for each part of
 * the GPU that it uses: two for rendering, one for computing or copying.
 *
 * It lives as long as a handle or a job holds it; the last hold may be given
 * back only where a thread may sleep, as the firmware is told first. */
#ifndef MINIKERN_KERNEL_PVR_CTX_H
#define MINIKERN_KERNEL_PVR_CTX_H

#include <stdbool.h>
#include <stdint.h>

#include "drivers/pvr/pvr_cccb.h"
#include "drivers/pvr/pvr_fw.h"
#include "kernel/drmdev.h"
#include "kernel/pvr_vmctx.h"

/* Linux's numbers. */
enum pvr_ctx_type { PVR_CTX_RENDER, PVR_CTX_COMPUTE, PVR_CTX_TRANSFER };
enum pvr_job_type { PVR_JOB_GEOMETRY, PVR_JOB_FRAGMENT, PVR_JOB_COMPUTE, PVR_JOB_TRANSFER, PVR_JOB_TYPES };

struct pvr_job;
struct pvr_ctx;

/* The jobs of one type, which run in their order. */
struct pvr_queue {
    struct pvr_ctx *ctx;
    enum pvr_job_type type;
    uint32_t offset; /* of its part of what the firmware knows of the context */
    struct pvr_cccb ring;
    struct pvr_fw_object ring_ctl, ring_bytes;
    struct pvr_fw_object state;    /* the firmware's, across switches */
    struct pvr_fw_object timeline; /* a word: the number of the last job that is done */
    uint32_t given, done;          /* numbers: of the last job given to the firmware, and done */
    uint64_t call_stack;           /* of geometry */
    struct pvr_job *first;         /* with the firmware, then waiting */
    struct pvr_queue *next;        /* among all (pvr_sched.c) */
};

struct pvr_ctx {
    uint32_t id; /* from 1, never used again: what the firmware reports */
    uint32_t refs;
    uint32_t pid; /* who made it */
    enum pvr_ctx_type type;
    uint32_t priority;
    bool closed; /* its handle is gone: what waits is not run any more */
    bool faulty; /* a job of it was lost: it takes no more */
    struct pvr_vmctx *vm;
    struct pvr_queue queue[2];
    uint32_t queues;
    void *told; /* what the firmware is told of it, to tell it again */
    uint32_t told_bytes;
    struct pvr_fw_object firmware;
    struct pvr_ctx *next;
};

const struct drm_request *pvr_ctx_request(uint32_t nr);

/* The client's context of that handle, held; NULL for none. */
struct pvr_ctx *pvr_ctx_get(const struct drm_client *c, uint32_t handle);
void pvr_ctx_hold(struct pvr_ctx *x);
void pvr_ctx_put(struct pvr_ctx *x);

/* The queue for that type of job, or NULL: the context is for others. */
struct pvr_queue *pvr_ctx_queue(struct pvr_ctx *x, enum pvr_job_type type);

void pvr_ctx_drop_all(struct drm_client *c);

/* The jobs the firmware ended since boot as one line of text (for
 * /proc/gpujobs): the count, and the last one's kind, context, process and
 * reason. A program's "the GPU did not finish the frame" is matched to it
 * (2026-12-30). How many bytes were written. */
uint32_t pvr_ctx_ended_text(char *out, uint32_t room);

/* Says in the log which job the firmware ended and why. True when it used an
 * address that it may not. */
bool pvr_ctx_say_reset(const struct rogue_fwif_fwccb_cmd_context_reset_data *d);

/* The debugger's `pvr_ctx`. */
void pvr_ctx_install_commands(void);

#endif
