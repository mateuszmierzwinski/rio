/* gpuended — the GPU jobs the firmware ended, as /proc/gpujobs tells them
 * (plan K10.14): how many since the boot, how many of them the firmware
 * named the cause, in how many events, the last one and the cause of the
 * latest event.
 *
 * A hang takes the program's queued jobs with it, and the firmware names
 * each of them a cause: of a run of causes within a second the first is
 * kept, as it is the one that hung, and the run is one event. Pure. */
#ifndef MINIKERN_CORE_GPUENDED_H
#define MINIKERN_CORE_GPUENDED_H

#include <stdbool.h>
#include <stdint.h>

#define GPUENDED_WHERE 160u
#define GPUENDED_BURST_NS 1000000000ull /* causes closer than this are one event */

struct gpuended_job {
    uint64_t ns;      /* when, on the kernel's clock */
    const char *kind; /* "geometry", ...: kept, not copied */
    const char *why;  /* the firmware's reason in words: kept, not copied */
    uint32_t job, ctx, pid, reason;
    bool fault;                 /* it faulted at an address */
    char where[GPUENDED_WHERE]; /* that address against its mappings; "" without a fault */
};

struct gpuended {
    uint64_t n, guilty_n, events, guilty_last_ns;
    struct gpuended_job last, guilty; /* the last of all, and the first cause of the latest event */
};

/* A job the firmware ended, kept; `guilty` when the firmware names the job
 * itself as the cause and not a bystander. */
void gpuended_note(struct gpuended *e, const struct gpuended_job *job, bool guilty);

/* The three lines of /proc/gpujobs: "ended_by_firmware:", then "ended_last:"
 * once a job was ended and "ended_cause:" once one was named the cause.
 * How many bytes, never more than `room`. */
uint32_t gpuended_text(const struct gpuended *e, char *out, uint32_t room);

#endif
