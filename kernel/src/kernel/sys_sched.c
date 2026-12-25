/* How much of the processor a thread gets: `setpriority` and `getpriority`,
 * and `sched_setscheduler` with the calls around it.
 *
 * A thread is named by its id, 0 being the caller, as on Linux: Mesa's
 * worker threads lower their own priority by id. **Asking for more is a
 * privilege** (`CAP_SYS_NICE`): until 2026-12-19 any user could take a
 * real-time priority, and a real-time thread keeps its hart for as long as
 * it likes. Another user's threads are not anybody's to change. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/caps.h"
#include "core/errno.h"
#include "core/fair.h"
#include "kernel/sched.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"

#define PRIO_PROCESS 0u

/* Finds a thread and whether the caller may change it. */
static int find_thread(uint64_t tid, struct sched_policy *now) {
    const struct uproc *me = uspace_current();
    const struct uproc *of = tid == 0 ? me : sched_proc_of(tid);
    if (of == NULL || !sched_policy_of(tid, now)) {
        return KERR_SRCH;
    }
    return of == me || of->uid == me->euid || of->euid == me->euid || uspace_capable(CAP_SYS_NICE)
               ? KERR_OK
               : KERR_PERM;
}

/* `setpriority(which, who, nice)`, for one thread. POSIX has the value
 * **clamped, not refused**: a caller that asks for -30 gets -20. */
static int64_t sys_setpriority(struct trapframe *tf) {
    struct sched_policy p;
    int32_t nice = fair_clamp_nice((int32_t)sysarg(tf, 2));
    int rc = sysarg(tf, 0) != PRIO_PROCESS ? KERR_INVAL : find_thread(sysarg(tf, 1), &p);
    if (rc != KERR_OK) {
        return rc;
    }
    if (nice < p.nice && !uspace_capable(CAP_SYS_NICE)) {
        return KERR_ACCES;
    }
    p.nice = nice;
    return sched_set_policy_of(sysarg(tf, 1), &p) ? 0 : KERR_SRCH;
}

/* `getpriority(which, who)`: **20 - nice**, 1 to 40, so that an error can be
 * told from an answer; every libc takes it back out. The nice value itself
 * was returned, so a libc reported 20 for an ordinary thread. */
static int64_t sys_getpriority(struct trapframe *tf) {
    struct sched_policy p;
    if (sysarg(tf, 0) != PRIO_PROCESS) {
        return KERR_INVAL;
    }
    return sched_policy_of(sysarg(tf, 1), &p) ? 20 - p.nice : KERR_SRCH;
}

/* The priorities a policy takes, as POSIX defines them: real-time 1 to 99,
 * the fair ones 0. False for a policy there is not. SCHED_BATCH and
 * SCHED_IDLE are fair threads that expect no hurry; they are remembered and
 * scheduled as any other. */
static bool priority_range(int32_t policy, int32_t *low, int32_t *high) {
    switch (policy) {
    case SCHED_FIFO:
    case SCHED_RR:
        *low = 1;
        *high = (int32_t)SCHED_RT_PRIORITY_MAX;
        return true;
    case SCHED_OTHER:
    case SCHED_BATCH:
    case SCHED_IDLE:
        *low = *high = 0;
        return true;
    default:
        return false;
    }
}

/* Gives a thread a policy and the priority at `param`, one int. */
static int64_t give_policy(uint64_t tid, int32_t policy, struct sched_policy *p, virt_t param) {
    int32_t priority = 0, low = 0, high = 0;
    if (param == 0 || !priority_range(policy, &low, &high)) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(&priority, param, sizeof priority) != KERR_OK) {
        return KERR_FAULT;
    }
    if (priority < low || priority > high) {
        return KERR_INVAL;
    }
    if (high != 0 && (uint32_t)priority > p->rt_priority && !uspace_capable(CAP_SYS_NICE)) {
        return KERR_PERM;
    }
    p->policy = policy;
    p->rt_priority = (uint32_t)priority;
    return sched_set_policy_of(tid, p) ? 0 : KERR_SRCH;
}

/* `sched_setscheduler(tid, policy, param)`. */
static int64_t sys_sched_setscheduler(struct trapframe *tf) {
    struct sched_policy p;
    int32_t policy = (int32_t)sysarg(tf, 1);
    int rc = find_thread(sysarg(tf, 0), &p);
    p.not_inherited = (policy & SCHED_RESET_ON_FORK) != 0;
    return rc != KERR_OK ? rc : give_policy(sysarg(tf, 0), policy & ~SCHED_RESET_ON_FORK, &p, sysarg(tf, 2));
}

/* `sched_setparam(tid, param)`: another priority under the same policy. */
static int64_t sys_sched_setparam(struct trapframe *tf) {
    struct sched_policy p;
    int rc = find_thread(sysarg(tf, 0), &p);
    return rc != KERR_OK ? rc : give_policy(sysarg(tf, 0), p.policy, &p, sysarg(tf, 1));
}

static int64_t sys_sched_getscheduler(struct trapframe *tf) {
    struct sched_policy p;
    return sched_policy_of(sysarg(tf, 0), &p) ? p.policy | (p.not_inherited ? SCHED_RESET_ON_FORK : 0) : KERR_SRCH;
}

static int64_t sys_sched_getparam(struct trapframe *tf) {
    struct sched_policy p;
    if (!sched_policy_of(sysarg(tf, 0), &p)) {
        return KERR_SRCH;
    }
    return uspace_copy_out(sysarg(tf, 1), &p.rt_priority, sizeof p.rt_priority) == KERR_OK
               ? 0
               : KERR_FAULT;
}

static int64_t sys_sched_get_priority_max(struct trapframe *tf) {
    int32_t low = 0, high = 0;
    return priority_range((int32_t)sysarg(tf, 0), &low, &high) ? high : KERR_INVAL;
}

static int64_t sys_sched_get_priority_min(struct trapframe *tf) {
    int32_t low = 0, high = 0;
    return priority_range((int32_t)sysarg(tf, 0), &low, &high) ? low : KERR_INVAL;
}

const struct syscall_entry sys_sched_table[] = {
    {118u, "sched_setparam", sys_sched_setparam},
    {119u, "sched_setscheduler", sys_sched_setscheduler},
    {120u, "sched_getscheduler", sys_sched_getscheduler},
    {121u, "sched_getparam", sys_sched_getparam},
    {125u, "sched_get_priority_max", sys_sched_get_priority_max},
    {126u, "sched_get_priority_min", sys_sched_get_priority_min},
    {140u, "setpriority", sys_setpriority},
    {141u, "getpriority", sys_getpriority},
    {0, NULL, NULL},
};
