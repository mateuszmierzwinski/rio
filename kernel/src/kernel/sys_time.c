/* The clocks and what runs on them: `clock_*`, the sleeps, `times`,
 * `getrusage`, the interval timer, and `getrandom` (plan B2.5).
 *
 * **CPU time** is charged where a thread leaves a hart (sched.c), kernel
 * time included, and a thread still running adds what it has run since. The
 * split a program asks for (`times`, `getrusage`) is user time as the trap
 * path measured it, and the rest.
 *
 * **The interval timer** is the process's (`ITIMER_REAL`, what `alarm` is
 * made of). It rings from the housekeeping beat, which the scheduler arms
 * for the soonest one: on time for one shot, and at most every 10 ms for one
 * that repeats. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/timer.h"
#include "core/caps.h"
#include "core/errno.h"
#include "kernel/random.h"
#include "kernel/sched.h"
#include "kernel/signal.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"
#include "kernel/wallclock.h"

#define NS_PER_S 1000000000ull
#define NS_PER_US 1000ull
#define NS_PER_TICK 10000000ull /* `times` counts hundredths: AT_CLKTCK is 100 */

enum {
    CLOCK_REALTIME = 0,
    CLOCK_MONOTONIC = 1,
    CLOCK_PROCESS_CPUTIME_ID = 2,
    CLOCK_THREAD_CPUTIME_ID = 3,
    CLOCK_MONOTONIC_RAW = 4,
    CLOCK_REALTIME_COARSE = 5,
    CLOCK_MONOTONIC_COARSE = 6,
    CLOCK_BOOTTIME = 7,
};

/* `struct timespec` and `struct timeval`: the second word is nanoseconds in
 * one and microseconds in the other. */
struct user_time {
    int64_t sec;
    int64_t part;
};

struct user_itimer {
    struct user_time interval;
    struct user_time value;
};

static struct user_time as_timespec(uint64_t ns) {
    return (struct user_time){(int64_t)(ns / NS_PER_S), (int64_t)(ns % NS_PER_S)};
}

static struct user_time as_timeval(uint64_t ns) {
    return (struct user_time){(int64_t)(ns / NS_PER_S), (int64_t)(ns % NS_PER_S / NS_PER_US)};
}

static int64_t put(virt_t at, const void *what, uint32_t n) {
    return uspace_copy_out(at, what, n) == KERR_OK ? 0 : KERR_FAULT;
}

/* ── the clocks ─────────────────────────────────────────────────────────── */

/* A CPU clock named by a negative id, as `pthread_getcpuclockid` and
 * `clock_getcpuclockid` make them: the complement of the thread or process
 * id above three bits, bit 2 for a thread. Id 0 is the caller. */
static int named_cpu_clock(int32_t clock, uint64_t *ns) {
    uint32_t id = (uint32_t)~(clock >> 3);
    const struct uproc *p = id == 0 ? uspace_current() : uspace_by_pid(id);
    if ((clock & 4) != 0) {
        uint64_t tid = id == 0 ? sched_current_tid() : id;
        return sched_proc_of(tid) == uspace_current() && sched_thread_cpu_ns(tid, ns) ? KERR_OK
                                                                                     : KERR_INVAL;
    }
    if (p == NULL) {
        return KERR_INVAL;
    }
    *ns = sched_process_cpu_ns(p);
    return KERR_OK;
}

/* What a clock reads now. KERR_INVAL for one there is not. The coarse clocks
 * and the raw one are exact here: there is one counter and nothing slews it. */
static int read_clock(int32_t clock, uint64_t *ns) {
    switch (clock) {
    case CLOCK_REALTIME:
    case CLOCK_REALTIME_COARSE:
        *ns = wallclock_ns();
        return KERR_OK;
    case CLOCK_MONOTONIC:
    case CLOCK_MONOTONIC_RAW:
    case CLOCK_MONOTONIC_COARSE:
    case CLOCK_BOOTTIME:
        *ns = timer_ns();
        return KERR_OK;
    case CLOCK_PROCESS_CPUTIME_ID:
        *ns = sched_process_cpu_ns(uspace_current());
        return KERR_OK;
    case CLOCK_THREAD_CPUTIME_ID:
        return sched_thread_cpu_ns(sched_current_tid(), ns) ? KERR_OK : KERR_INVAL;
    default:
        return clock < 0 ? named_cpu_clock(clock, ns) : KERR_INVAL;
    }
}

static int64_t sys_clock_gettime(struct trapframe *tf) {
    uint64_t ns = 0;
    int rc = read_clock((int32_t)sysarg(tf, 0), &ns);
    struct user_time out = as_timespec(ns);
    return rc != KERR_OK ? rc : put(sysarg(tf, 1), &out, sizeof out);
}

/* `clock_getres(clock, res)`: a nanosecond, which is the unit the clocks
 * count in, as Linux says of a machine with a one-shot timer. */
static int64_t sys_clock_getres(struct trapframe *tf) {
    uint64_t ns = 0;
    int rc = read_clock((int32_t)sysarg(tf, 0), &ns);
    struct user_time out = {0, 1};
    if (rc != KERR_OK || sysarg(tf, 1) == 0) {
        return rc;
    }
    return put(sysarg(tf, 1), &out, sizeof out);
}

/* clock_settime(CLOCK_REALTIME, ts): `CAP_SYS_TIME`, as on Linux. The board
 * has no real-time clock and a card boot has no `minikern.time`, so without
 * this a booted system believed it was 1970 for good — and an S3 server
 * refuses every signed request as "time too skewed". Other clocks cannot be
 * set (EINVAL), and the nanoseconds must be a fraction of a second. */
static int64_t sys_clock_settime(struct trapframe *tf) {
    struct user_time ts;
    if (!uspace_capable(CAP_SYS_TIME)) {
        return KERR_PERM;
    }
    if (sysarg(tf, 0) != CLOCK_REALTIME) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(&ts, sysarg(tf, 1), sizeof ts) != KERR_OK) {
        return KERR_FAULT;
    }
    if (ts.sec < 0 || ts.part < 0 || ts.part >= 1000000000) {
        return KERR_INVAL;
    }
    return wallclock_set_ns((uint64_t)ts.sec * NS_PER_S + (uint64_t)ts.part);
}

/* ── sleeping ───────────────────────────────────────────────────────────── */

/* Reports what a sleep had left, into `rem` when the caller gave one. */
static int64_t interrupted_sleep(uint64_t deadline, virt_t rem) {
    uint64_t now = timer_ns(), left = deadline > now ? deadline - now : 0;
    struct user_time out = as_timespec(left);
    if (rem != 0 && uspace_copy_out(rem, &out, sizeof out) != KERR_OK) {
        return KERR_FAULT;
    }
    return KERR_INTR;
}

/* Sleeps to `deadline`. **A signal ends it early, and says so**: `EINTR`
 * and the time left, which is how a program that sleeps in a loop keeps its
 * interval. Returning 0 there — as this did — told the program the whole
 * time had passed. A wake-up with no signal behind it sleeps again. */
static int64_t sleep_until_or_signal(uint64_t deadline, virt_t rem) {
    while (timer_ns() < deadline) {
        if (!sched_sleep_until(deadline)) {
            /* No thread to block — before the scheduler is running. Then
             * the clock is the only thing to wait on. */
            __asm__ volatile("wfi");
            timer_forget_the_cycles();
            continue;
        }
        if (timer_ns() < deadline && sched_signal_pending()) {
            return interrupted_sleep(deadline, rem);
        }
    }
    return 0;
}

#define TIMER_ABSTIME 1u

/* `clock_nanosleep(clock, flags, req, rem)`: what `sleep()` and `usleep()`
 * call through a libc. Relative or `TIMER_ABSTIME`, on the clocks that run
 * while a program sleeps; `rem` only for a relative sleep, as on Linux. */
static int64_t sys_clock_nanosleep(struct trapframe *tf) {
    uint64_t clock = sysarg(tf, 0), want = 0;
    int rc = syscall_read_timespec(sysarg(tf, 2), &want);
    if (rc != KERR_OK) {
        return rc;
    }
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC && clock != CLOCK_BOOTTIME) {
        return KERR_INVAL;
    }
    if ((sysarg(tf, 1) & TIMER_ABSTIME) != 0) {
        return sleep_until_or_signal(syscall_absolute_deadline(clock == CLOCK_REALTIME, want), 0);
    }
    return sleep_until_or_signal(timer_ns() + want, sysarg(tf, 3));
}

/* `nanosleep(req, rem)`. **A sleep sleeps for as long as it was asked**: a
 * clamp to one second reported success for a wait that had not happened. */
static int64_t sys_nanosleep(struct trapframe *tf) {
    uint64_t want = 0;
    int rc = syscall_read_timespec(sysarg(tf, 0), &want);
    if (rc != KERR_OK) {
        return rc;
    }
    syscall_trace_sleep("nanosleep", want);
    return sleep_until_or_signal(timer_ns() + want, sysarg(tf, 1));
}

/* ── time used ──────────────────────────────────────────────────────────── */

/* A process's CPU time in its two parts. The user part is measured apart and
 * a moment later, so it is held to the whole. */
struct cpu_use {
    uint64_t user;
    uint64_t sys;
};

static struct cpu_use use_of(const struct uproc *p) {
    uint64_t user = uspace_user_ns(p), all = sched_process_cpu_ns(p);
    user = user < all ? user : all;
    return (struct cpu_use){user, all - user};
}

/* `times(buf)`: this process's time and its waited-for children's, in
 * hundredths of a second, and the time since boot as the result. */
static int64_t sys_times(struct trapframe *tf) {
    const struct uproc *me = uspace_current();
    struct cpu_use mine = use_of(me);
    int64_t out[4] = {(int64_t)(mine.user / NS_PER_TICK), (int64_t)(mine.sys / NS_PER_TICK),
                      (int64_t)(me->children_user_ns / NS_PER_TICK),
                      (int64_t)(me->children_sys_ns / NS_PER_TICK)};
    if (sysarg(tf, 0) != 0 && put(sysarg(tf, 0), out, sizeof out) != 0) {
        return KERR_FAULT;
    }
    return (int64_t)(timer_ns() / NS_PER_TICK);
}

/* `struct rusage`: two times, then fourteen counts. The counts this kernel
 * keeps none of read 0, as Linux leaves the ones it does not maintain. */
struct user_rusage {
    struct user_time user;
    struct user_time sys;
    int64_t maxrss_kib;
    int64_t unkept[13];
};
_Static_assert(sizeof(struct user_rusage) == 144u, "struct rusage is 144 bytes on LP64");

int64_t syscall_put_rusage(virt_t at, uint64_t user_ns, uint64_t sys_ns, uint64_t rss) {
    struct user_rusage out = {.user = as_timeval(user_ns),
                              .sys = as_timeval(sys_ns),
                              .maxrss_kib = (int64_t)(rss / 1024u)};
    return put(at, &out, sizeof out);
}

int64_t syscall_put_rusage_of(virt_t at, const struct uproc *p) {
    struct cpu_use use = use_of(p);
    return syscall_put_rusage(at, use.user, use.sys, 0);
}

#define RUSAGE_SELF 0
#define RUSAGE_CHILDREN (-1)
#define RUSAGE_THREAD 1

/* `getrusage(who, usage)`. The resident size is the present one. A thread's
 * time is not split: all of it is called user time. */
static int64_t sys_getrusage(struct trapframe *tf) {
    const struct uproc *me = uspace_current();
    struct cpu_use use = use_of(me);
    uint64_t ns = 0;
    switch ((int32_t)sysarg(tf, 0)) {
    case RUSAGE_SELF:
        return syscall_put_rusage(sysarg(tf, 1), use.user, use.sys, uspace_resident_bytes(me));
    case RUSAGE_CHILDREN:
        return syscall_put_rusage(sysarg(tf, 1), me->children_user_ns, me->children_sys_ns, 0);
    case RUSAGE_THREAD:
        (void)sched_thread_cpu_ns(sched_current_tid(), &ns);
        return syscall_put_rusage(sysarg(tf, 1), ns, 0, uspace_resident_bytes(me));
    default:
        return KERR_INVAL;
    }
}

/* ── the interval timer ─────────────────────────────────────────────────── */

/* The soonest alarm of any process, 0 for none: the scheduler asks on every
 * return to user mode, so it is a number and not a search. Protected, like
 * every alarm, by the kernel lock. */
static uint64_t soonest_alarm;

static uint64_t next_alarm(uint64_t now_ns) {
    (void)now_ns;
    return soonest_alarm;
}

/* Rings one process's alarm if it is due, and sets the next one past now. */
static void ring_if_due(struct uproc *p, uint64_t now) {
    if (p->zombie || p->alarm_ns == 0 || p->alarm_ns > now) {
        return;
    }
    if (p->alarm_every_ns == 0) {
        p->alarm_ns = 0;
    } else {
        p->alarm_ns += ((now - p->alarm_ns) / p->alarm_every_ns + 1u) * p->alarm_every_ns;
    }
    uspace_deliver_signal(p, SIGALRM);
}

/* The beat's hook, and what `setitimer` calls after a change: rings what is
 * due and finds the soonest of the rest. */
static void ring_alarms(void) {
    uint64_t now = timer_ns(), soonest = 0;
    for (uint32_t i = 0, pid = 0; (pid = uspace_pid_at(i)) != UINT32_MAX; i++) {
        struct uproc *p = pid != 0 ? uspace_by_pid(pid) : NULL;
        if (p == NULL) {
            continue;
        }
        ring_if_due(p, now);
        if (!p->zombie && p->alarm_ns != 0 && (soonest == 0 || p->alarm_ns < soonest)) {
            soonest = p->alarm_ns;
        }
    }
    soonest_alarm = soonest;
}

/* Puts the hook on the beat the first time anyone sets a timer. The list of
 * hooks is finite and a refused one would be a timer that never rings. */
static int hook_the_beat(void) {
    static bool hooked;
    int rc = hooked ? KERR_OK : timer_add_housekeeping_when(ring_alarms, next_alarm);
    hooked = rc == KERR_OK;
    return rc;
}

static int timeval_ns(const struct user_time *tv, uint64_t *ns) {
    if (tv->sec < 0 || tv->part < 0 || tv->part >= 1000000) {
        return KERR_INVAL;
    }
    *ns = ((uint64_t)tv->sec > UINT32_MAX ? UINT32_MAX : (uint64_t)tv->sec) * NS_PER_S +
          (uint64_t)tv->part * NS_PER_US;
    return KERR_OK;
}

/* What is left of the caller's timer. One about to ring says a microsecond,
 * never 0, which would say it was not set. */
static struct user_itimer timer_left(const struct uproc *p) {
    uint64_t now = timer_ns(), left = p->alarm_ns > now ? p->alarm_ns - now : 0;
    left = p->alarm_ns != 0 && left < NS_PER_US ? NS_PER_US : left;
    return (struct user_itimer){as_timeval(p->alarm_every_ns), as_timeval(left)};
}

#define ITIMER_REAL 0u

/* `getitimer(which, value)`. The two CPU-time timers are not built. */
static int64_t sys_getitimer(struct trapframe *tf) {
    struct user_itimer left = timer_left(uspace_current());
    return sysarg(tf, 0) != ITIMER_REAL ? KERR_INVAL : put(sysarg(tf, 1), &left, sizeof left);
}

static int64_t sys_setitimer(struct trapframe *tf) {
    struct uproc *me = uspace_current();
    struct user_itimer old = timer_left(me), want = {0};
    uint64_t value = 0, every = 0;
    int rc;
    if (sysarg(tf, 0) != ITIMER_REAL) {
        return KERR_INVAL;
    }
    if (sysarg(tf, 1) != 0 && uspace_copy_in(&want, sysarg(tf, 1), sizeof want) != KERR_OK) {
        return KERR_FAULT;
    }
    rc = timeval_ns(&want.value, &value);
    rc = rc != KERR_OK ? rc : timeval_ns(&want.interval, &every);
    rc = rc != KERR_OK ? rc : hook_the_beat();
    if (rc != KERR_OK) {
        return rc;
    }
    me->alarm_ns = value != 0 ? timer_ns() + value : 0;
    me->alarm_every_ns = every;
    ring_alarms();
    return sysarg(tf, 2) != 0 ? put(sysarg(tf, 2), &old, sizeof old) : 0;
}

/* ── randomness ─────────────────────────────────────────────────────────── */

#define GRND_NONBLOCK 1u
#define GRND_RANDOM 2u
#define GRND_INSECURE 4u
/* The most one call gives: the kernel lock is held while it is made, and a
 * short count is an answer every caller has to take. */
#define RANDOM_MAX 65536u

/* `getrandom(buf, n, flags)`: never blocks here, so the flags change
 * nothing; asking for two contradictory kinds at once is refused. */
static int64_t sys_getrandom(struct trapframe *tf) {
    uint64_t n = sysarg(tf, 1) < RANDOM_MAX ? sysarg(tf, 1) : RANDOM_MAX, flags = sysarg(tf, 2);
    if ((flags & ~(uint64_t)(GRND_NONBLOCK | GRND_RANDOM | GRND_INSECURE)) != 0 ||
        (flags & (GRND_RANDOM | GRND_INSECURE)) == (GRND_RANDOM | GRND_INSECURE)) {
        return KERR_INVAL;
    }
    if (!uspace_can_write(sysarg(tf, 0), (uint32_t)n)) {
        return KERR_FAULT;
    }
    random_fill((void *)(uintptr_t)sysarg(tf, 0), (uint32_t)n);
    return (int64_t)n;
}

const struct syscall_entry sys_time_table[] = {
    {101u, "nanosleep", sys_nanosleep},
    {102u, "getitimer", sys_getitimer},
    {103u, "setitimer", sys_setitimer},
    {112u, "clock_settime", sys_clock_settime},
    {SYS_CLOCK_GETTIME, "clock_gettime", sys_clock_gettime},
    {114u, "clock_getres", sys_clock_getres},
    {115u, "clock_nanosleep", sys_clock_nanosleep},
    {153u, "times", sys_times},
    {165u, "getrusage", sys_getrusage},
    {278u, "getrandom", sys_getrandom},
    {0, NULL, NULL},
};
