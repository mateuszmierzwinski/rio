#include "kernel/fastcall.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "kernel/sched.h"
#include "kernel/seccomp.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"
#include "kernel/wallclock.h"

#define SYS_GETUID 174u
#define SYS_GETEUID 175u
#define SYS_GETGID 176u
#define SYS_GETEGID 177u

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_MONOTONIC_RAW 4
#define CLOCK_REALTIME_COARSE 5
#define CLOCK_MONOTONIC_COARSE 6
#define CLOCK_BOOTTIME 7

#define NS_PER_S 1000000000ull

static bool off;

void fastcall_enable(bool on) {
    off = !on;
}

/* Whether this thread's call may skip the usual way at all. Everything read
 * is the thread's own or one word: nothing here can be half changed. */
static bool may_skip_the_lock(const struct uproc *me) {
    return !off && me != NULL && me->seccomp.mode == SECCOMP_MODE_DISABLED && !syscall_tracing_calls() &&
           !sched_current_is_ended() && !sched_signal_pending();
}

/* A clock that is the counter, or the counter and the epoch. */
static bool read_plain_clock(uint64_t clock, uint64_t *ns) {
    switch (clock) {
    case CLOCK_REALTIME:
    case CLOCK_REALTIME_COARSE:
        *ns = wallclock_ns();
        return true;
    case CLOCK_MONOTONIC:
    case CLOCK_MONOTONIC_RAW:
    case CLOCK_MONOTONIC_COARSE:
    case CLOCK_BOOTTIME:
        *ns = timer_ns();
        return true;
    default:
        return false; /* a CPU-time clock: the scheduler's books, under the lock */
    }
}

/* `clock_gettime(clock, ts)`: answered when the clock is plain and the
 * timespec went into the program's memory. */
static bool clock_gettime_now(struct trapframe *tf) {
    uint64_t at = tf->x[11], ns = 0;
    if (at == 0 || (at & 7u) != 0 || at >= USER_TOP - 16u || !read_plain_clock(tf->x[10], &ns)) {
        return false;
    }
    if (trap_store_user_pair(at, ns / NS_PER_S, ns % NS_PER_S) != 0) {
        return false;
    }
    tf->x[10] = 0;
    return true;
}

/* The caller's own ids. */
static bool own_id(const struct uproc *me, uint64_t nr, uint64_t *id) {
    switch (nr) {
    case SYS_GETPID:
        *id = uspace_pid_of(me);
        return true;
    case SYS_GETTID:
        *id = (uint64_t)syscall_current_tid();
        return true;
    case SYS_GETUID:
        *id = me->uid;
        return true;
    case SYS_GETEUID:
        *id = me->euid;
        return true;
    case SYS_GETGID:
        *id = me->gid;
        return true;
    case SYS_GETEGID:
        *id = me->egid;
        return true;
    default:
        return false;
    }
}

bool fastcall_try(struct trapframe *tf) {
    const struct uproc *me = sched_current_proc();
    uint64_t nr = tf->x[17];
    if (!may_skip_the_lock(me)) {
        return false;
    }
    if (nr == SYS_CLOCK_GETTIME ? !clock_gettime_now(tf) : !own_id(me, nr, &tf->x[10])) {
        return false;
    }
    tf->sepc += 4u; /* past the `ecall`, which is always four bytes */
    return true;
}
