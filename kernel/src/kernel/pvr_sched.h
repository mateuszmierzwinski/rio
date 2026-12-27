/* pvr_sched — the jobs of all contexts, from their submission until they are
 * done (plan C8.4).
 *
 * A queue's jobs go to the firmware in order, each once all it waits for is
 * done, or is itself with the firmware: then the firmware waits for it, as it
 * is told which number of which queue to wait for. The last thing that the
 * firmware does of a job is to write its number, and an interrupt follows.
 *
 * `pvr_sched_run` does it all without sleeping, for whoever changed something:
 * the interrupt's thread, a program that submits. A thread of its own does
 * what may sleep: waking the GPU, and giving back what jobs held. */
#ifndef MINIKERN_KERNEL_PVR_SCHED_H
#define MINIKERN_KERNEL_PVR_SCHED_H

#include <stdbool.h>
#include <stdint.h>

#include "core/syncobj.h"
#include "kernel/pvr_ctx.h"
#include "kernel/pvr_target.h"

enum pvr_job_state { PVR_JOB_WAITING, PVR_JOB_IN_FIRMWARE, PVR_JOB_DONE };

/* One thing that a job waits for. */
struct pvr_dep {
    struct sync_fence *fence; /* a leaf, held */
    struct pvr_ctx *holds;    /* whose number the firmware looks at for us, until we are done */
    struct pvr_dep *next;
};

struct pvr_job {
    uint32_t id; /* what the firmware names it by */
    enum pvr_job_type type;
    enum pvr_job_state state;
    struct pvr_ctx *ctx; /* held */
    struct pvr_queue *queue;
    uint32_t command; /* ROGUE_FWIF_CCB_CMD_TYPE_* */
    void *data;       /* the command's, kmalloc'd */
    uint32_t bytes;
    uint32_t number;         /* on the queue's timeline, once with the firmware */
    struct sync_fence *done; /* signalled with it */
    struct pvr_target_data *target; /* held: the picture that it sorts for or paints */
    /* Geometry and the fragments that it is sorted for go to the firmware in
     * one step, so that it can paint in between when the pages run out. */
    struct pvr_job *pair;
    struct pvr_dep *deps;
    uint64_t given_ns; /* when the firmware got it */
    struct pvr_job *next;
};

/* `/proc/gpujobs`: for each kind of job how many ended, how long they were
 * with the firmware in all and at worst; and for fragments how long after
 * their geometry had ended (the painting itself). `echo 0 >` starts anew.
 * How a frame's time divides between sorting triangles into tiles and
 * painting them is the first question about a slow frame. */
uint32_t pvr_sched_times(char *out, uint32_t room);
int32_t pvr_sched_times_reset(const char *text, uint32_t n);

void pvr_sched_start(void); /* its thread; once */

void pvr_sched_add_queue(struct pvr_queue *q);
void pvr_sched_remove_queue(struct pvr_queue *q); /* it has no jobs */

/* What a job and its least of commands take in the ring. */
uint32_t pvr_sched_job_bytes(const struct pvr_job *j);

/* Adds a fence that j waits for, all its leaves. KERR_NOMEM. */
int pvr_sched_wait_for(struct pvr_job *j, struct sync_fence *f);

/* Two jobs in a row of one request: whether the second is what the first is
 * sorted for; then they go together. */
void pvr_sched_pair(struct pvr_job *geometry, struct pvr_job *fragments);

/* Takes the job over. It runs as soon as it can: `pvr_sched_run`. */
void pvr_sched_push(struct pvr_job *j);
void pvr_sched_run(void);

/* A fence anywhere was signalled: somebody may wait for it. */
void pvr_sched_look_again(void);

/* Jobs of x that still wait are done without having run. */
void pvr_sched_cancel(struct pvr_ctx *x);

/* The GPU was halted in the middle of its work: jobs that it had are done, as
 * far as anybody waits for them, and their contexts are faulty. */
void pvr_sched_lost(void);

/* Jobs with the firmware; and for how long none of them was done or ended, in
 * ns. Not how old one is: it may wait for its turn behind others. */
uint32_t pvr_sched_running(uint64_t *without_progress_ns);

/* The firmware ended a job by force: that is progress too. */
void pvr_sched_progress(void);

/* Whether the firmware has a job of x. */
bool pvr_sched_is_running(const struct pvr_ctx *x);

/* Frees a job that was never pushed. May sleep. */
void pvr_job_free(struct pvr_job *j);

#endif
