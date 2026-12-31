#include "core/gpuended.h"

#include "lib/kfmt.h"

void gpuended_note(struct gpuended *e, const struct gpuended_job *job, bool guilty) {
    e->n++;
    e->last = *job;
    if (!guilty) {
        return;
    }
    if (e->guilty_n == 0 || job->ns - e->guilty_last_ns > GPUENDED_BURST_NS) {
        e->guilty = *job;
        e->events++;
    }
    e->guilty_n++;
    e->guilty_last_ns = job->ns;
}

/* One ended job as a line: what its name is, then its kind, context, process, when and why. */
static uint32_t job_line(const char *name, const struct gpuended_job *j, char *out, uint32_t room) {
    int n = kfmt_snprintf(out, room, "%s: a %s job (%u) of context %u, process %u, %llu s after boot: %s (%u)%s%s\n", name,
                          j->kind != NULL ? j->kind : "other", j->job, j->ctx, j->pid,
                          (unsigned long long)(j->ns / 1000000000ull), j->why != NULL ? j->why : "", j->reason,
                          j->fault ? ", at GPU address " : "", j->where);
    return n > 0 ? (uint32_t)n : 0u;
}

uint32_t gpuended_text(const struct gpuended *e, char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "ended_by_firmware: %llu jobs, %llu of them named the cause, in %llu events\n",
                                          (unsigned long long)e->n, (unsigned long long)e->guilty_n,
                                          (unsigned long long)e->events);
    if (e->n != 0 && at < room) {
        at += job_line("ended_last", &e->last, out + at, room - at);
    }
    if (e->guilty_n != 0 && at < room) {
        at += job_line("ended_cause", &e->guilty, out + at, room - at);
    }
    return at < room ? at : room;
}
