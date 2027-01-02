#include "kernel/fastcall.h"

#include "kernel/statcache.h"

#include <stddef.h>

#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/trap.h"
#include "core/errno.h"
#include "core/futexop.h"
#include "core/sigrules.h"
#include "kernel/sched.h"
#include "kernel/seccomp.h"
#include "kernel/signal.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"
#include "kernel/wallclock.h"

#define SYS_FCNTL_NR 25u
#define SYS_NEWFSTATAT_NR 79u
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
    return !off && me != NULL && !syscall_tracing_calls() && !sched_current_is_ended() && !sched_signal_pending();
}

/* Whether the process's own filters let this very call through. A browser's
 * sandboxed processes all have one, and refusing them the short way left nine
 * futex wakes in ten on the long one. The filters are run here as the long
 * way runs them, on the same arguments; anything but a plain "allow" (an
 * errno, a trap, a kill, a log line) is the long way's to carry out. A filter
 * is only ever added, and published whole (`seccomp_add_filter`). */
static bool its_filters_allow(const struct uproc *me, const struct trapframe *tf) {
    uint64_t args[6];
    if (me->seccomp.mode == SECCOMP_MODE_DISABLED) {
        return true;
    }
    if (me->seccomp.mode != SECCOMP_MODE_FILTER) {
        return false;
    }
    for (uint32_t i = 0; i < 6u; i++) {
        args[i] = tf->x[10u + i];
    }
    return seccomp_decide(me, tf->x[17], args, tf->sepc) == SECCOMP_RET_ALLOW;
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

static uint64_t wakes_of_nobody;

uint64_t fastcall_futex_wakes(void) {
    return __atomic_load_n(&wakes_of_nobody, __ATOMIC_RELAXED);
}

/* `futex(addr, FUTEX_WAKE | FUTEX_PRIVATE, n)` when no thread of this address
 * space is waiting there or about to: 0 woken, as the long way would find
 * after a search of every thread (sched.h, K8.3). Seven wakes in ten under a
 * browser are such. Anything else about the call (no private flag, a bad
 * address, an empty bitset) is the long way's to answer. */
/* The same wake when somebody may be waiting, unless `minikern.wakeheld`: made under the scheduler's
 * lock alone (sched.h, plan K4.2 stage 2e). A count that is not a plain small number is the long
 * way's to judge. */
static bool wake_of_somebody(struct trapframe *tf, uint32_t bits) {
    uint32_t woke = 0;
    if (tf->x[12] > 0x7fffffffu || !sched_futex_wake_user_free(tf->x[10], (uint32_t)tf->x[12], bits, &woke)) {
        return false;
    }
    tf->x[10] = woke;
    return true;
}

static bool futex_wake_of_nobody(struct trapframe *tf) {
    uint32_t op = (uint32_t)tf->x[11], cmd = op & ~FUTEX_FLAG_PRIVATE;
    if ((op & FUTEX_FLAG_PRIVATE) == 0 || (cmd != FUTEX_CMD_WAKE && cmd != FUTEX_CMD_WAKE_BITSET)) {
        return false;
    }
    if ((cmd == FUTEX_CMD_WAKE_BITSET && (uint32_t)tf->x[15] == 0) || !futex_address_valid(tf->x[10])) {
        return false;
    }
    if (!sched_futex_nobody_waits_user(tf->x[10])) {
        return wake_of_somebody(tf, cmd == FUTEX_CMD_WAKE_BITSET ? (uint32_t)tf->x[15] : 0xffffffffu);
    }
    (void)__atomic_add_fetch(&wakes_of_nobody, 1u, __ATOMIC_RELAXED);
    tf->x[10] = 0;
    return true;
}

static uint64_t waits_not_needed;

uint64_t fastcall_futex_waits(void) {
    return __atomic_load_n(&waits_not_needed, __ATOMIC_RELAXED);
}

/* `futex(addr, FUTEX_WAIT | FUTEX_PRIVATE, expected, NULL)` when the word no
 * longer holds `expected`: EAGAIN, as the long way answers after taking the
 * lock to read the same word (a third of the waits under a browser). Read
 * under the trap handler's guard: an address that does not hold still, a
 * word that still matches, a timeout to check or any other form of the call
 * is the long way's. */
static bool futex_wait_not_needed(struct trapframe *tf) {
    uint32_t op = (uint32_t)tf->x[11], cmd = op & ~FUTEX_FLAG_PRIVATE, now = 0;
    uint64_t at = tf->x[10];
    if ((op & FUTEX_FLAG_PRIVATE) == 0 || cmd != FUTEX_CMD_WAIT || tf->x[13] != 0 || !futex_address_valid(at) ||
        at >= USER_TOP - 4u) {
        return false;
    }
    if (trap_load_user_word(at, &now) != 0 || now == (uint32_t)tf->x[12]) {
        return false;
    }
    (void)__atomic_add_fetch(&waits_not_needed, 1u, __ATOMIC_RELAXED);
    tf->x[10] = (uint64_t)(int64_t)KERR_AGAIN;
    return true;
}

/* **A futex wait that sleeps, and wakes, without the kernel lock** (plan K4.2, stage 3, step 1;
 * the default; `minikern.waitheld` turns it off): a private FUTEX_WAIT, timed or not, whose word still matches. The thread
 * says what it expects, reads the word under the trap handler's guard, and sleeps under the
 * scheduler's lock alone. Woken with nothing wanted of it, it goes back to its program from here.
 * Otherwise its answer is put in the frame and the way back is made under the kernel lock
 * (`fastcall_finish`), as the long way would have made it. */
static uint64_t slept_on[SMP_MAX_HARTS]; /* the call's first argument, for a restart after a signal */

/* A 64-bit number of the program's at `at`, read as two words under the trap handler's guard. */
static bool load_user_u64(uint64_t at, uint64_t *out) {
    uint32_t low = 0, high = 0;
    if (trap_load_user_word(at, &low) != 0 || trap_load_user_word(at + 4u, &high) != 0) {
        return false;
    }
    *out = (uint64_t)high << 32 | low;
    return true;
}

/* The wait's deadline in uptime nanoseconds from its relative `struct timespec` at `timeout` (0:
 * none, the deadline 0). False for anything the long way must judge or report: an address that is
 * not the program's or does not hold still, a time that is not one. */
static bool wait_deadline_of(uint64_t timeout, uint64_t *deadline) {
    uint64_t seconds = 0, nanos = 0;
    *deadline = 0;
    if (timeout == 0) {
        return true;
    }
    if ((timeout & 7u) != 0 || timeout >= USER_TOP - 16u || !load_user_u64(timeout, &seconds) ||
        !load_user_u64(timeout + 8u, &nanos) || nanos >= 1000000000ull || seconds > 4000000000ull) {
        return false;
    }
    *deadline = timer_ns() + seconds * 1000000000ull + nanos;
    return true;
}

/* What the call answers for how its sleep ended. */
static int64_t wait_answer(enum sched_free_wait how, uint64_t deadline) {
    if (how == SCHED_FREE_WAIT_WOKEN || how == SCHED_FREE_WAIT_WOKEN_AND_WANTED) {
        return 0;
    }
    return how == SCHED_FREE_WAIT_TIMED_OUT || (deadline != 0 && timer_ns() >= deadline) ? KERR_TIMEDOUT : KERR_INTR;
}

static bool futex_wait_asleep(struct trapframe *tf) {
    uint32_t op = (uint32_t)tf->x[11], now = 0, h;
    uint64_t at = tf->x[10], deadline = 0;
    enum sched_free_wait how;
    if (op != (FUTEX_CMD_WAIT | FUTEX_FLAG_PRIVATE) || !futex_address_valid(at) || at >= USER_TOP - 4u ||
        !wait_deadline_of(tf->x[13], &deadline)) {
        return false;
    }
    sched_futex_expect_user(at);
    if (trap_load_user_word(at, &now) != 0 || now != (uint32_t)tf->x[12]) {
        sched_futex_expect_no_more();
        return false; /* a fault is the long way's; a word that changed is `futex_wait_not_needed`'s */
    }
    if (deadline != 0 && timer_ns() >= deadline) {
        sched_futex_expect_no_more();
        tf->x[10] = (uint64_t)(int64_t)KERR_TIMEDOUT; /* no time to wait in: as the long way answers before it would sleep */
        return true;
    }
    how = sched_futex_wait_user_free(at, 0xffffffffu, deadline);
    sched_futex_expect_no_more();
    if (how == SCHED_FREE_WAIT_NOT) {
        return false;
    }
    tf->x[10] = (uint64_t)wait_answer(how, deadline);
    if (how != SCHED_FREE_WAIT_WOKEN && how != SCHED_FREE_WAIT_TIMED_OUT) {
        h = smp_hart_index();
        slept_on[h < SMP_MAX_HARTS ? h : 0u] = at;
        trap_finish_under_the_lock();
    }
    return true;
}

void fastcall_finish(struct trapframe *tf) {
    uint32_t h = smp_hart_index();
    if ((int64_t)tf->x[10] == KERR_INTR && sig_call_restarts(SYS_FUTEX, tf->x[13] != 0)) {
        signal_note_interrupted(slept_on[h < SMP_MAX_HARTS ? h : 0u], tf->sepc - 4u); /* as the long way notes it */
    }
}

/* The call answered here, or false for the usual way. */
static bool answered(const struct uproc *me, struct trapframe *tf) {
    switch (tf->x[17]) {
    case SYS_CLOCK_GETTIME:
        return clock_gettime_now(tf);
    case SYS_FUTEX:
        return futex_wake_of_nobody(tf) || futex_wait_not_needed(tf) || futex_wait_asleep(tf);
    case SYS_FCNTL_NR:
        return uspace_fcntl_without_the_lock(tf);
    case SYS_NEWFSTATAT_NR:
        return statcache_answer(tf, (struct statcache_asker){me->euid, me->gid});
    default:
        return own_id(me, tf->x[17], &tf->x[10]);
    }
}

/* Whether the call is one of those answered here at all: asked first, so that every other call pays one
 * comparison for this door and not the questions about the thread. */
static bool is_one_of_ours(uint64_t nr) {
    return nr == SYS_CLOCK_GETTIME || nr == SYS_FUTEX || nr == SYS_NEWFSTATAT_NR || nr == SYS_FCNTL_NR || nr == SYS_GETPID ||
           nr == SYS_GETTID || (nr >= SYS_GETUID && nr <= SYS_GETEGID);
}

bool fastcall_try(struct trapframe *tf) {
    const struct uproc *me;
    if (!is_one_of_ours(tf->x[17])) {
        return false;
    }
    me = sched_current_proc();
    if (!may_skip_the_lock(me) || !its_filters_allow(me, tf) || !answered(me, tf)) {
        return false;
    }
    tf->sepc += 4u; /* past the `ecall`, which is always four bytes */
    return true;
}
