/* A thread's own system calls: the thread half of `clone`, `futex`,
 * `set_tid_address`, `exit`, `tkill` and `tgkill` (plan B2.1, B2.2).
 *
 * Two runtimes use them differently, and both must work. **Go** makes its
 * threads with no thread pointer and no tid words, and blocks them with
 * plain FUTEX_WAIT and FUTEX_WAKE. **A libc's pthreads** ask the kernel for
 * more, and fail silently without it:
 *   - CLONE_SETTLS gives the thread its own thread pointer; without it every
 *     thread runs on its parent's thread-local storage;
 *   - CLONE_PARENT_SETTID stores the id `pthread_kill` will use;
 *   - CLONE_CHILD_CLEARTID is how a thread lets go of what it holds at the
 *     very end: musl leaves with its thread-list lock taken, and the kernel's
 *     clear-and-wake of that word is the unlock. Ignored, the next thread to
 *     exit and the joiner waited for ever (found 2026-12-18);
 *   - FUTEX_REQUEUE moves a condition variable's waiters to its mutex.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/futexop.h"
#include "kernel/areafile.h"
#include "kernel/sched.h"
#include "kernel/signal.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"

#define CLONE_VM 0x00000100u
#define CLONE_THREAD 0x00010000u
#define CLONE_SETTLS 0x00080000u
#define CLONE_PARENT_SETTID 0x00100000u
#define CLONE_CHILD_CLEARTID 0x00200000u
#define CLONE_CHILD_SETTID 0x01000000u

#define SYS_TKILL 130u
#define REG_TP 4u /* x4, the thread pointer */

/* put_tid stores a thread id at a user address, when the flag asks for it.
 * A bad address is the caller's loss and not an error: the thread exists by
 * then, and Linux ignores the same failure. */
static void put_tid(uint64_t flags, uint64_t flag, virt_t at, uint64_t tid) {
    uint32_t value = (uint32_t)tid;
    if ((flags & flag) != 0) {
        (void)uspace_copy_out(at, &value, sizeof value);
    }
}

/* A cloned **thread**, which is what `CLONE_THREAD` means: everything
 * shared. `sys_proc.c` decides which kind of clone was asked for and calls
 * this for the thread case. The arguments are riscv's order: flags, stack,
 * parent tid, thread pointer, child tid.
 *
 * **The stack gets a range check only, and that is correct here.** The
 * kernel never touches it: it becomes the child's stack pointer in user
 * mode, so one pointing into the kernel faults on the child's first push and
 * shows up as its own SIGSEGV.
 *
 * The child cannot run before the tid words are written: the kernel lock is
 * held from the spawn to the end of this call. */
int64_t syscall_clone_thread(struct trapframe *tf) {
    uint64_t flags = sysarg(tf, 0), stack = sysarg(tf, 1), tid = 0;
    struct trapframe child = *tf;
    int rc;
    if ((flags & CLONE_VM) == 0 || (flags & CLONE_THREAD) == 0) {
        return KERR_NOSYS;
    }
    if (stack == 0 || stack >= USER_TOP) {
        return KERR_INVAL;
    }
    child.sepc = tf->sepc + 4u; /* after the `ecall`, or the child clones again */
    if ((flags & CLONE_SETTLS) != 0) {
        child.x[REG_TP] = sysarg(tf, 3);
    }
    rc = sched_spawn(&child, stack, &tid);
    if (rc != KERR_OK) {
        return rc;
    }
    put_tid(flags, CLONE_PARENT_SETTID, sysarg(tf, 2), tid);
    put_tid(flags, CLONE_CHILD_SETTID, sysarg(tf, 4), tid);
    if ((flags & CLONE_CHILD_CLEARTID) != 0) {
        sched_set_clear_tid(tid, sysarg(tf, 4));
    }
    return (int64_t)tid;
}

/* `set_tid_address(addr)`: the caller's clear-on-exit word, and its **thread**
 * id back. It answered the process id, which a libc keeps as its main
 * thread's id and later signals. */
static int64_t sys_set_tid_address(struct trapframe *tf) {
    sched_set_clear_tid(sched_current_tid(), sysarg(tf, 0));
    return syscall_current_tid();
}

/* One thread ending, as against the whole program. A Go runtime's worker
 * threads end with `exit`; `exit_group` is what `main` returning does, and
 * conflating the two kills the program the first time a worker finishes.
 *
 * The clear-on-exit word is written here, while the thread still has its
 * address space, and one waiter is woken: the last thing it does. */
static int64_t sys_exit_thread(struct trapframe *tf) {
    const uint32_t zero = 0;
    virt_t word = sched_take_clear_tid();
    if (word != 0 && uspace_copy_out(word, &zero, sizeof zero) == KERR_OK) {
        (void)sched_futex_wake_user(word, 1, FUTEX_BITSET_ANY);
    }
    sched_exit_thread((int64_t)(sysarg(tf, 0) & SYSCALL_EXIT_CODE_MASK));
    return 0; /* not reached */
}

/* read_word reads the futex word at addr: the test the caller's sleep or
 * requeue depends on. Nothing between it and the sleep gives up the kernel
 * lock, so no wake can come between. */
static int read_word(virt_t addr, uint32_t *value) {
    if (!uspace_can_read(addr, sizeof *value)) {
        return KERR_FAULT;
    }
    *value = *(const volatile uint32_t *)(uintptr_t)addr;
    return KERR_OK;
}

/* wait_deadline turns a wait's timeout argument into a monotonic deadline,
 * 0 for none. A time already past is 1, the earliest deadline there is. */
static int wait_deadline(virt_t timeout, const struct futex_request *r, uint64_t *deadline) {
    uint64_t ns = 0;
    *deadline = 0;
    if (timeout == 0) {
        return KERR_OK;
    }
    int rc = syscall_read_timespec(timeout, &ns);
    if (rc != KERR_OK) {
        return rc;
    }
    *deadline = r->absolute ? syscall_absolute_deadline(r->realtime, ns) : timer_ns() + ns;
    *deadline = *deadline != 0 ? *deadline : 1u;
    syscall_trace_sleep("futex", *deadline > timer_ns() ? *deadline - timer_ns() : 0u);
    return KERR_OK;
}

/* **A shared futex in an area** (plan X1.4): a word without FUTEX_PRIVATE,
 * in a mapping of an area, is keyed by (the area, its offset in it), so every
 * process that maps the area finds the same futex at whatever address it
 * mapped it. False, and the ordinary key, for anything else. */
static bool area_key(const struct futex_request *r, virt_t addr, uint64_t *space, virt_t *key) {
    struct uproc *p = uspace_current();
    const struct vma *v = p != NULL && r->shared ? vma_find(&p->vmas, addr) : NULL;
    struct area *a = v != NULL ? areafile_of(v->file) : NULL;
    if (a == NULL) {
        return false;
    }
    *space = (uint64_t)(uintptr_t)a; /* a kernel address: never 0, never a page-table root */
    *key = v->offset + (addr - v->start) + 4u; /* no futex lives at key 0 */
    return true;
}

static bool wait_on(const struct futex_request *r, virt_t addr, uint64_t deadline) {
    uint64_t space;
    virt_t key;
    return area_key(r, addr, &space, &key) ? sched_futex_wait_keyed(space, key, deadline, r->bits)
                                           : sched_futex_wait_user(addr, deadline, r->bits);
}

static uint32_t wake_on(const struct futex_request *r, virt_t addr, uint32_t count) {
    uint64_t space;
    virt_t key;
    return area_key(r, addr, &space, &key) ? sched_futex_wake_keyed(space, key, count, r->bits)
                                           : sched_futex_wake_user(addr, count, r->bits);
}

/* futex_wait sleeps while the word holds `expected`: KERR_AGAIN when it
 * does not (the wake already happened), KERR_TIMEDOUT at the deadline, and
 * KERR_INTR when a signal ended the sleep. */
static int64_t wait_while_expected(struct trapframe *tf, const struct futex_request *r) {
    virt_t addr = sysarg(tf, 0);
    uint64_t deadline = 0;
    uint32_t value = 0;
    int rc = wait_deadline(sysarg(tf, 3), r, &deadline);
    rc = rc != KERR_OK ? rc : read_word(addr, &value);
    if (rc != KERR_OK) {
        return rc;
    }
    if (value != (uint32_t)sysarg(tf, 2)) {
        return KERR_AGAIN;
    }
    if (deadline != 0 && timer_ns() >= deadline) {
        return KERR_TIMEDOUT;
    }
    if (wait_on(r, addr, deadline)) {
        return 0;
    }
    return deadline != 0 && timer_ns() >= deadline ? KERR_TIMEDOUT : KERR_INTR;
}

/* The wait, counted as one from before the word is read until it is over:
 * what lets a wake that would find nobody skip the kernel lock (sched.h). */
static int64_t futex_wait(struct trapframe *tf, const struct futex_request *r) {
    uint64_t space;
    virt_t key;
    int64_t rc;
    if (area_key(r, sysarg(tf, 0), &space, &key)) {
        sched_futex_expect_keyed(space, key); /* what the wait sleeps on, not where this program mapped it */
    } else {
        sched_futex_expect_user(sysarg(tf, 0));
    }
    rc = wait_while_expected(tf, r);
    sched_futex_expect_no_more();
    return rc;
}

/* futex_requeue wakes up to arg 2 waiters and moves up to arg 3 (the
 * timeout's slot) to the word at arg 4; with `compare`, only while the first
 * word still holds arg 5. Returns woken plus moved, as Linux does. */
static int64_t futex_requeue(struct trapframe *tf, const struct futex_request *r) {
    virt_t from = sysarg(tf, 0), to = sysarg(tf, 4);
    uint32_t wake = (uint32_t)sysarg(tf, 2), move = (uint32_t)sysarg(tf, 3), value = 0;
    int rc = KERR_OK;
    if (!futex_counts_valid(wake, move) || !futex_address_valid(to)) {
        return KERR_INVAL;
    }
    if (!uspace_can_read(to, sizeof value)) {
        return KERR_FAULT;
    }
    rc = r->compare ? read_word(from, &value) : KERR_OK;
    if (rc != KERR_OK) {
        return rc;
    }
    if (r->compare && value != (uint32_t)sysarg(tf, 5)) {
        return KERR_AGAIN;
    }
    uint32_t woken = sched_futex_wake_user(from, wake, r->bits);
    return (int64_t)woken + sched_futex_move_user(from, to, move);
}

/* How futex calls end, for the question of which could be answered without
 * the kernel lock (plan K8.3): a wait whose word had already changed, and a
 * wake that found nobody. */
static struct futex_counts counted;

void sys_thread_futex_counts(struct futex_counts *out) {
    *out = counted;
}

static int64_t count_wait(int64_t rc) {
    counted.waits++;
    counted.waits_not_needed += rc == KERR_AGAIN ? 1u : 0u;
    return rc;
}

static int64_t count_wake(int64_t woken) {
    counted.wakes++;
    counted.wakes_of_nobody += woken == 0 ? 1u : 0u;
    return woken;
}

/* `futex(addr, op, val, timeout, addr2, val3)`, what every runtime blocks its
 * threads on. The wake count is the **third** argument, the slot a wait uses
 * for the value it expects: read from the wrong slot, a wake finds 0, wakes
 * nobody and reports success, and that cost a deadlock to find. */
static int64_t sys_futex(struct trapframe *tf) {
    struct futex_request r;
    int rc = futex_decode((uint32_t)sysarg(tf, 1), (uint32_t)sysarg(tf, 5), &r);
    if (rc != KERR_OK) {
        return rc;
    }
    if (!futex_address_valid(sysarg(tf, 0))) {
        return sysarg(tf, 0) == 0 ? KERR_FAULT : KERR_INVAL;
    }
    switch (r.kind) {
    case FUTEX_DO_WAIT:
        return count_wait(futex_wait(tf, &r));
    case FUTEX_DO_WAKE:
        return count_wake(wake_on(&r, sysarg(tf, 0), (uint32_t)sysarg(tf, 2)));
    default:
        return futex_requeue(tf, &r);
    }
}

/* Whether a runtime may signal its own threads (`minikern.nopreempt` turns
 * it off). Async preemption is the one signal that arrives at an arbitrary
 * instruction in ordinary code, so when something corrupts user data under
 * load it is the first thing worth subtracting. */
static bool tgkill_allowed = true;

void syscall_allow_tgkill(bool on) {
    tgkill_allowed = on;
}

/* signal_thread raises signo on **the named thread**, not on its process: a
 * runtime preempting a goroutine has chosen which thread to interrupt. With
 * signal 0 it only asks whether it could. tgid 0 means any process. */
static int64_t signal_thread(uint32_t tgid, uint64_t tid, uint32_t signo) {
    struct uproc *target = sched_proc_of(tid);
    if (signo >= SIG_COUNT || tid == 0) {
        return KERR_INVAL;
    }
    if (target == NULL || (tgid != 0 && uspace_pid_of(target) != tgid)) {
        return KERR_SRCH;
    }
    if (!syscall_may_signal(target, signo)) {
        return KERR_PERM;
    }
    if (signo != 0 && uspace_signal_is_for_process(target, signo)) {
        uspace_deliver_signal_from(target, signo, signal_from_sender(SI_TKILL));
        return 0; /* a stop stops the whole process, whichever thread was named */
    }
    return signo == 0 || sched_raise_on_thread(tid, signo, signal_from_sender(SI_TKILL)) ? 0
                                                                                         : KERR_SRCH;
}

/* `tgkill(tgid, tid, sig)`: what Go preempts with, and what a libc uses when
 * it knows the process. The thread must belong to it, so an id reused by
 * another process is not signalled by mistake. */
static int64_t sys_tgkill(struct trapframe *tf) {
    if (!tgkill_allowed) {
        return 0; /* accepted and dropped: a missed preemption, not an error */
    }
    if ((uint32_t)sysarg(tf, 0) == 0) {
        return KERR_INVAL;
    }
    return signal_thread((uint32_t)sysarg(tf, 0), sysarg(tf, 1), (uint32_t)sysarg(tf, 2));
}

/* `tkill(tid, sig)`: the older form, which musl's `pthread_kill` and `raise`
 * use. It was missing, so `pthread_kill` said it had worked and nothing
 * arrived. */
static int64_t sys_tkill(struct trapframe *tf) {
    return signal_thread(0, sysarg(tf, 0), (uint32_t)sysarg(tf, 1));
}

const struct syscall_entry sys_thread_table[] = {
    {SYS_TKILL, "tkill", sys_tkill},
    {SYS_TGKILL, "tgkill", sys_tgkill},
    {SYS_EXIT, "exit", sys_exit_thread},
    {SYS_SET_TID_ADDRESS, "set_tid_address", sys_set_tid_address},
    {SYS_FUTEX, "futex", sys_futex},
    {0, NULL, NULL},
};
