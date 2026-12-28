#include "kernel/signal.h"

#include <stddef.h>

#include "arch/riscv/fp.h"
#include "core/console.h"
#include "arch/riscv/sigframe.h"
#include "core/errno.h"
#include "core/sigrules.h"
#include "arch/riscv/timer.h"
#include "kernel/klock.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"

/* The **process's** dispositions: which handler is installed for which
 * signal. That much is correctly process-wide — a handler is installed for
 * the program, not for a thread.
 *
 * Everything that belongs to a thread lives in the thread (`struct
 * thread_signals`): the mask, the pending set and the alternate stack. That
 * division is not cosmetic. A shared mask lets one thread unblock a signal
 * inside another thread's critical section; a shared alternate stack lets
 * two threads deliver handlers onto the same memory and clobber each other's
 * saved registers. The second one produced a Go program panicking with
 * "WaitGroup misuse" on code that misuses nothing — once in 36 runs, found
 * by a stress loop and by nothing else.
 *
 * A named struct because resetting it needs a type to name: `typeof` is not
 * C17, which this is built as. */
/* What is left here is a counter and a switch. The **dispositions live in
 * the process** (`struct uproc::actions`), because two processes must not
 * share handlers — a child that execs resets them all to default, and a
 * shared table would reset its parent's too. */
struct signal_state {
    uint64_t delivered;
    /* **Per signal, because an aggregate hides a storm.** A failing board
     * run reported 306,450 signals delivered where a passing one reports
     * about twenty, and that number says nothing about *which* signal was
     * being delivered three hundred thousand times — which is the first
     * thing worth knowing about a storm. */
    uint64_t by_signal[SIG_COUNT];
};

static struct signal_state sig;

/* The running process's dispositions, or NULL outside a process. */
static struct user_sigaction *actions(void) {
    struct uproc *p = uspace_current();
    return p == NULL ? NULL : p->actions;
}

/* Not a secret, just a value that is not plausible as anything else. */
#define SIGFRAME_COOKIE 0x5349474652414d45ull /* "SIGFRAME" */

static uint64_t clobbered_frames;

/* The calling thread's signal state. Every path here runs on behalf of a
 * thread; a NULL means something asked about signals outside a process. */
static struct thread_signals *mine(void) {
    return sched_current_signals();
}

/* Delivery can be turned off from the command line (`minikern.nosignals`).
 *
 * It is a bisecting tool, kept because it earned its place: when a Go
 * program started failing its own internal consistency checks under load,
 * the only way to find out whether signal delivery was involved was to take
 * it away and run the same stress loop again. A kernel with several new
 * subsystems needs a way to subtract one. */
static bool delivery_off;

void signal_set_delivery(bool on) {
    delivery_off = !on;
}

/* `li a7, 139; ecall` — `rt_sigreturn`, as two instructions.
 *
 * Written out as bytes rather than assembled from a label, because this is
 * **copied into the process's address space**: it has to be position
 * independent and it has to be exactly these instructions, and a reader
 * should be able to see both facts without going to another file.
 *
 *   08b00893   addi a7, zero, 139
 *   00000073   ecall
 */
static const uint8_t trampoline[] = {0x93, 0x08, 0xb0, 0x08, 0x73, 0x00, 0x00, 0x00};

const uint8_t *signal_trampoline_code(uint32_t *bytes) {
    *bytes = (uint32_t)sizeof trampoline;
    return trampoline;
}

static bool valid_signal(uint32_t signo) {
    return signo >= 1u && signo < SIG_COUNT;
}

static uint64_t bit_of(uint32_t signo) {
    return 1ull << (signo - 1u);
}

/* SIGKILL and SIGSTOP, which no mask may hold back, whatever was asked. */
#define UNBLOCKABLE ((1ull << (SIGKILL - 1)) | (1ull << (SIGSTOP - 1)))

_Static_assert(SIG_ORIGINS == SIG_COUNT, "an origin for every signal number");

void signal_reset(void) {
    struct user_sigaction *a = actions();
    sig.delivered = 0;
    /* Every handler back to default, which is what a process starting — or
     * one that has just execed — must see. The ABI says an exec keeps the
     * mask and the pending set but resets every *handler*, because the
     * handlers belonged to code that is no longer there. */
    for (uint32_t i = 0; a != NULL && i < SIG_COUNT; i++) {
        /* An **ignored** signal stays ignored, which is how `nohup` works. */
        uint64_t keep = a[i].sa_handler == SIG_IGN ? SIG_IGN : SIG_DFL;
        a[i] = (struct user_sigaction){.sa_handler = keep};
    }
}

int signal_action(uint32_t signo, const struct user_sigaction *in, struct user_sigaction *out) {
    struct user_sigaction *a = actions();
    /* SIGKILL and SIGSTOP cannot be caught or ignored. A kernel that allowed
     * it would have no way left to stop a process. */
    if (!valid_signal(signo) || a == NULL ||
        (in != NULL && (signo == SIGKILL || signo == SIGSTOP))) {
        return KERR_INVAL;
    }
    /* Read before anything is written: both pointers may be one. */
    struct user_sigaction want = in != NULL ? *in : a[signo];
    want.sa_mask &= ~UNBLOCKABLE;
    if (out != NULL) {
        *out = a[signo];
    }
    a[signo] = want;
    return KERR_OK;
}

/* Changes a thread's mask as `sigprocmask` names the ways; SIGKILL and
 * SIGSTOP stay out of it whatever was asked. */
static int change_mask(struct thread_signals *me, uint32_t how, uint64_t want) {
    switch (how) {
    case SIG_BLOCK:
        me->blocked |= want;
        break;
    case SIG_UNBLOCK:
        me->blocked &= ~want;
        break;
    case SIG_SETMASK:
        me->blocked = want;
        break;
    default:
        return KERR_INVAL;
    }
    me->blocked &= ~UNBLOCKABLE;
    return KERR_OK;
}

int signal_mask(uint32_t how, const uint64_t *set, uint64_t *old) {
    struct thread_signals *me = mine();
    uint64_t want = set != NULL ? *set : 0; /* before *old is written: they may be one */
    if (me == NULL) {
        return KERR_SRCH;
    }
    if (old != NULL) {
        *old = me->blocked;
    }
    return set == NULL ? KERR_OK : change_mask(me, how, want);
}

/* Whether the interrupted code was already running on the alternate stack —
 * which it is whenever a signal arrives inside a handler. */
static bool already_on_altstack(const struct thread_signals *me, virt_t sp) {
    return me->altstack_sp != 0 && sp >= me->altstack_sp &&
           sp < me->altstack_sp + me->altstack_size;
}

/* `ss_flags` as `sigaltstack` reports it: whether there is one, and whether
 * the thread is on it now. */
static int32_t altstack_state(const struct thread_signals *me, virt_t sp) {
    if (me->altstack_size == 0 || (me->altstack_flags & SS_DISABLE) != 0) {
        return SS_DISABLE;
    }
    return already_on_altstack(me, sp) ? SS_ONSTACK : 0;
}

int signal_altstack_at(virt_t current_sp, const struct user_sigaltstack *in,
                       struct user_sigaltstack *out) {
    struct thread_signals *me = mine();
    if (me == NULL) {
        return KERR_SRCH;
    }
    if (out != NULL) {
        out->ss_sp = me->altstack_sp;
        out->ss_size = me->altstack_size;
        out->ss_flags = altstack_state(me, current_sp);
        out->pad = 0;
    }
    /* Changing the alternate stack while running on it is refused, because
     * the frame that will be returned through is on it. */
    if (in != NULL && already_on_altstack(me, current_sp)) {
        return KERR_PERM;
    }
    if (in != NULL && (in->ss_flags & ~(SS_DISABLE | SS_ONSTACK)) != 0) {
        return KERR_INVAL;
    }
    if (in != NULL) {
        me->altstack_sp = in->ss_sp;
        me->altstack_size = in->ss_size;
        me->altstack_flags = in->ss_flags;
    }
    return KERR_OK;
}

int signal_altstack(const struct user_sigaltstack *in, struct user_sigaltstack *out) {
    /* No stack pointer to judge "am I on it?" with, so it cannot refuse a
     * change made from inside a handler. Kept for callers that have no
     * frame; the syscall uses the form above. */
    return signal_altstack_at(0, in, out);
}

void signal_raise_fault(uint32_t signo, virt_t fault_address, int32_t code) {
    struct thread_signals *me = mine();
    if (me != NULL) {
        me->pending &= ~bit_of(signo); /* a fault's own address, not an older sender's */
    }
    signal_raise_on(me, signo, (struct sig_origin){.code = code, .value = fault_address});
    /* Marked as coming from a fault, which is what makes it un-ignorable:
     * see `signal_is_fatal`. */
    if (me != NULL) {
        me->forced = signo;
    }
}

struct sig_origin signal_from_sender(int32_t code) {
    const struct uproc *me = uspace_current();
    uint64_t pid = me != NULL ? me->pid : 0, uid = me != NULL ? me->uid : 0;
    return (struct sig_origin){.code = code, .value = pid | uid << 32};
}

/* A pending set, where each of its signals came from, and how many more of
 * each real-time one there are: a thread's own, or a process's. */
struct pending_set {
    uint64_t *bits;
    struct sig_origin *origins;
    uint16_t *queued;
};

static struct pending_set own_pending(struct thread_signals *who) {
    return (struct pending_set){&who->pending, who->origin, who->queued};
}

static struct pending_set shared_pending(struct uproc *p) {
    return (struct pending_set){&p->shared_pending, p->shared_origin, p->shared_queued};
}

/* Adds signo. An ordinary one already pending keeps its first origin: the
 * two become one delivery. A **real-time** one is counted, as each sent is
 * owed a delivery; they were merged too, and a program that counts them
 * (libc-test's raise-race sends 100) waited for ever. Their origins are the
 * first one's. */
static void pend(struct pending_set set, uint32_t signo, struct sig_origin from) {
    bool already = (*set.bits & bit_of(signo)) != 0;
    if (!already) {
        set.origins[signo] = from;
    } else if (signo >= SIG_REALTIME_FIRST && set.queued[signo - SIG_REALTIME_FIRST] < UINT16_MAX) {
        set.queued[signo - SIG_REALTIME_FIRST]++;
    }
    *set.bits |= bit_of(signo);
}

/* Takes one signo off a set that has it. */
static struct sig_origin unpend(struct pending_set set, uint32_t signo) {
    if (signo >= SIG_REALTIME_FIRST && set.queued[signo - SIG_REALTIME_FIRST] != 0) {
        set.queued[signo - SIG_REALTIME_FIRST]--;
    } else {
        *set.bits &= ~bit_of(signo);
    }
    return set.origins[signo];
}

void signal_raise_on(struct thread_signals *who, uint32_t signo, struct sig_origin from) {
    if (who != NULL && valid_signal(signo)) {
        pend(own_pending(who), signo, from);
    }
}

void signal_raise_shared(struct uproc *p, uint32_t signo, struct sig_origin from) {
    if (p != NULL && valid_signal(signo)) {
        pend(shared_pending(p), signo, from);
    }
}

bool signal_wakes(const struct thread_signals *who, uint32_t signo) {
    return valid_signal(signo) && ((who->blocked & ~who->waiting) & bit_of(signo)) == 0;
}

/* does_nothing: whether an action leaves a signal without effect. */
static bool does_nothing(const struct user_sigaction *a, uint32_t signo) {
    return a->sa_handler == SIG_IGN || (a->sa_handler == SIG_DFL && sig_ignored_by_default(signo));
}

bool signal_dropped_by(const struct thread_signals *who, const struct uproc *p, uint32_t signo) {
    return p != NULL && valid_signal(signo) && does_nothing(&p->actions[signo], signo) &&
           ((who->blocked | who->waiting) & bit_of(signo)) == 0;
}

bool signal_unblocked_in(const struct thread_signals *who, uint32_t signo) {
    return valid_signal(signo) && (who->blocked & bit_of(signo)) == 0;
}

uint64_t signal_deliverable_for(const struct thread_signals *who, const struct uproc *p) {
    uint64_t shared = p != NULL ? p->shared_pending : 0;
    return (who->pending | shared) & ~who->blocked;
}

/* Takes signal `signo` off what is waiting for the running thread and says
 * where it came from: its own copy first, the process's otherwise — so one
 * `kill` is delivered once, to one thread. */
static struct sig_origin take(struct thread_signals *me, uint32_t signo) {
    struct uproc *p = uspace_current();
    return (me->pending & bit_of(signo)) != 0 || p == NULL ? unpend(own_pending(me), signo)
                                                           : unpend(shared_pending(p), signo);
}

/* info_of is what a handler, or a waiter, is told about a signal. */
static struct user_siginfo info_of(uint32_t signo, struct sig_origin from) {
    return (struct user_siginfo){.si_signo = (int32_t)signo,
                                 .si_code = from.code,
                                 .si_addr = from.value,
                                 .si_status = from.status};
}

/* lowest is the lowest signal number in set, or 0. */
static uint32_t lowest(uint64_t set) {
    return set != 0 ? (uint32_t)__builtin_ctzll(set) + 1u : 0u;
}

/* The lowest-numbered signal that is pending — for this thread or for its
 * process — and not blocked, or 0. Lowest first because that is the order
 * the ABI promises, and a runtime that expects SIGSEGV before SIGURG gets
 * it. */
static uint32_t next_deliverable(const struct thread_signals *me) {
    return lowest(signal_deliverable_for(me, uspace_current()));
}

uint64_t signal_pending_blocked(void) {
    const struct thread_signals *me = mine();
    const struct uproc *p = uspace_current();
    return me != NULL && p != NULL ? (me->pending | p->shared_pending) & me->blocked : 0;
}

/* The look of `signal_wait`: the signal taken (its number), KERR_INTR for another the thread must
 * take, KERR_AGAIN past the deadline, or 0: nothing yet. */
static int looked_for(struct thread_signals *me, const struct uproc *p, uint64_t set, uint64_t deadline_ns,
                      struct user_siginfo *info) {
    uint32_t signo = lowest((me->pending | p->shared_pending) & set);
    if (signo != 0) {
        *info = info_of(signo, take(me, signo));
        return (int)signo;
    }
    if (signal_deliverable_for(me, p) != 0) {
        return KERR_INTR;
    }
    return deadline_ns != 0 && timer_ns() >= deadline_ns ? KERR_AGAIN : 0;
}

int signal_wait(uint64_t set, uint64_t deadline_ns, struct user_siginfo *info) {
    struct thread_signals *me = mine();
    const struct uproc *p = uspace_current();
    set &= ~UNBLOCKABLE;
    while (me != NULL && p != NULL) {
        int found;
        me->waiting = set;
        sched_wait_begin(&me->waiting); /* before the look: a signal sent from here on is not slept through */
        found = looked_for(me, p, set, deadline_ns, info);
        if (found != 0) {
            me->waiting = 0;
            sched_wait_cancel();
            return found;
        }
        (void)sched_wait_block(&me->waiting, deadline_ns);
        me->waiting = 0;
    }
    return KERR_SRCH;
}

void signal_note_interrupted(uint64_t a0, virt_t pc) {
    struct thread_signals *me = mine();
    if (me != NULL) {
        me->restart = true;
        me->restart_a0 = a0;
        me->restart_pc = pc;
    }
}

/* settle_interrupted decides an interrupted call's end: made again (its
 * argument and its `ecall` put back) or left to report EINTR. */
static void settle_interrupted(struct thread_signals *me, struct trapframe *tf, bool again) {
    if (me->restart && again) {
        tf->x[10] = me->restart_a0;
        tf->sepc = me->restart_pc;
    }
    me->restart = false;
}

bool signal_is_fatal(uint32_t *signo) {
    struct thread_signals *me = mine();
    const struct user_sigaction *a = actions();
    uint32_t s;
    if (me == NULL || a == NULL) {
        return false;
    }
    /* A **fault's** signal that cannot be delivered is fatal whatever the
     * program asked for: blocked, ignored, or arriving while its own handler
     * runs. Linux calls this forcing the signal, and the reason is that the
     * alternative is not "the program continues" — the faulting instruction
     * is retried, faults again, and the machine spends the rest of its life
     * on it. This kernel printed four million identical fault lines before
     * that was fixed. */
    if (me->forced != 0 && (me->pending & bit_of(me->forced)) != 0) {
        bool blocked = (me->blocked & bit_of(me->forced)) != 0;
        uint64_t handler = a[me->forced].sa_handler;
        if (blocked || handler == SIG_DFL || handler == SIG_IGN) {
            *signo = me->forced;
            return true;
        }
    }
    s = next_deliverable(me);
    if (s == 0) {
        return false;
    }
    /* No handler means the default action, and for everything this kernel
     * raises the default action is to end the process. Ignoring is the one
     * exception and is handled by clearing it here. */
    if (does_nothing(&a[s], s)) {
        (void)take(me, s);
        return signal_is_fatal(signo);
    }
    if (a[s].sa_handler == SIG_DFL) {
        *signo = s;
        return true;
    }
    return false;
}

/* Where the handler's stack starts: the alternate stack when the action
 * asked for one and one is set, otherwise the interrupted stack.
 *
 * The alternate stack matters for the case it exists for — a stack that has
 * overflowed cannot carry the frame that would report the overflow — and a
 * runtime sets one per thread for exactly that. */
/* Where the handler's frame goes.
 *
 * The alternate stack when the action asked for one and the thread has one —
 * that is what it is for, since a stack that has overflowed cannot carry the
 * frame that would report the overflow.
 *
 * **But not from the top if the thread is already on it.** A second signal
 * arriving inside a handler must put its frame *below* the first one's, not
 * back at the top: starting again at the top overwrites the frame the outer
 * handler will return through, so the outer handler resumes with whatever
 * the inner one left there. That is a corrupted register set delivered to
 * ordinary code, and it showed up as a Go program failing its own
 * consistency checks about one run in twelve under load — never as anything
 * to do with signals. Go's asynchronous preemption makes nested signals
 * ordinary rather than rare. */
static virt_t handler_stack(const struct thread_signals *me, const struct user_sigaction *a,
                            const struct trapframe *tf) {
    bool want_alt = (a->sa_flags & SA_ONSTACK) != 0 && me->altstack_sp != 0 &&
                    (me->altstack_flags & SS_DISABLE) == 0;
    if (!want_alt) {
        return tf->x[2];
    }
    if (already_on_altstack(me, tf->x[2])) {
        return tf->x[2];
    }
    return me->altstack_sp + me->altstack_size;
}

/* Fills the context a handler will read, and that `rt_sigreturn` will read
 * back. The register order is the ABI's: `pc`, then `x1`..`x31`. */
static void save_context(const struct thread_signals *me, struct rt_sigframe *frame,
                         const struct trapframe *tf) {
    frame->uc = (struct user_ucontext){0};
    frame->uc.uc_sigmask[0] = me->restore_mask ? me->saved_mask : me->blocked;
    frame->uc.uc_stack.ss_sp = me->altstack_sp;
    frame->uc.uc_stack.ss_size = me->altstack_size;
    frame->uc.uc_stack.ss_flags = altstack_state(me, tf->x[2]);
    /* A cookie in a word no part of the ABI reads, checked on the way back.
     * A frame that comes back changed has been written over by something —
     * a nested handler placed wrongly, a stack that was too small — and
     * without this the only evidence is the program misbehaving later with
     * a register set that is nearly right. */
    frame->uc.pad = SIGFRAME_COOKIE ^ (uint64_t)(uintptr_t)frame;
    frame->uc.uc_mcontext.sc_regs.pc = tf->sepc;
    for (uint32_t i = 1; i < 32u; i++) {
        frame->uc.uc_mcontext.sc_regs.x[i - 1u] = tf->x[i];
    }
    /* The floating-point registers too, into the place the ABI puts them.
     * A handler is ordinary code and will use them; without this it
     * overwrites whatever the interrupted code was holding, and the damage
     * appears after the handler returns, in code that has nothing to do
     * with it. */
    fp_save(&frame->uc.uc_mcontext.sc_fpregs);
}

#define SEGV_MAPERR_CODE 1 /* si_code: nothing mapped at the address */

static uint64_t refused_frames;

/* A frame that cannot be written where it would go — the stack pointer, or
 * the alternate stack, is unmapped, read-only or not a user address at all.
 *
 * **It used to be written anyway**, wherever `sp` pointed: a thread could
 * set its stack pointer into the kernel's half and have the next signal
 * write eight hundred bytes of register values it chose over kernel memory.
 * Now the process ends with SIGSEGV, as Linux's `force_sigsegv` ends it,
 * and the handler is reset first, since delivering SIGSEGV to the same
 * stack would fail the same way. */
static bool refuse_the_frame(virt_t sp, const char *what) {
    /* Said every time — each one ends a process, so they cannot flood —
     * because the refusal is the evidence: a frame aimed at kernel memory
     * that happened not to be writable would fault and end the process
     * just the same, and only this line tells the two apart. */
    klock_tag(KLOCK_TAG_STEP + 0x33u);
    kprintf("signal: pid %u's frame at %llx not %s: not its memory\n",
            uspace_current() != NULL ? uspace_current()->pid : 0u, (unsigned long long)sp, what);
    actions()[SIGSEGV].sa_handler = SIG_DFL;
    signal_raise_fault(SIGSEGV, sp, SEGV_MAPERR_CODE);
    refused_frames++;
    return false;
}

uint64_t signal_refused_frames(void) {
    return refused_frames;
}

/* enter_handler writes the frame at sp (checked writable) and points tf at
 * the handler: a0 the signal, a1 its siginfo, a2 the interrupted context,
 * and ra **this process's** trampoline. With address randomisation the page
 * is at `p->trampoline`, and the un-randomised constant is the stack. */
static void enter_handler(struct trapframe *tf, struct thread_signals *me, struct user_sigaction *a,
                          uint32_t signo, virt_t sp) {
    struct rt_sigframe *frame = (struct rt_sigframe *)(uintptr_t)sp;
    settle_interrupted(me, tf, (a->sa_flags & SA_RESTART) != 0);
    save_context(me, frame, tf);
    me->restore_mask = false; /* the frame carries it now */
    frame->info = info_of(signo, take(me, signo));
    /* Blocked while the handler runs, plus whatever it asked to block, so a
     * fault inside a SIGSEGV handler does not recurse for ever. */
    me->blocked |= a->sa_mask | ((a->sa_flags & SA_NODEFER) != 0 ? 0u : bit_of(signo));
    tf->x[2] = sp;
    tf->x[10] = signo;
    tf->x[11] = (uint64_t)(uintptr_t)&frame->info;
    tf->x[12] = (uint64_t)(uintptr_t)&frame->uc;
    tf->x[1] = uspace_trampoline();
    tf->sepc = a->sa_handler;
    if ((a->sa_flags & SA_RESETHAND) != 0) {
        a->sa_handler = SIG_DFL;
    }
}

bool signal_deliver(struct trapframe *tf) {
    struct thread_signals *me = delivery_off ? NULL : mine();
    uint32_t signo = me != NULL ? next_deliverable(me) : 0;
    klock_tag(KLOCK_TAG_STEP + 0x35u);
    if (signo == 0) {
        return false;
    }
    struct user_sigaction *a = &actions()[signo];
    if (a->sa_handler == SIG_DFL || a->sa_handler == SIG_IGN) {
        return false; /* the caller deals with the default action */
    }
    /* The frame goes **below** the stack pointer, 16-byte aligned, which the
     * ABI requires of any stack pointer — a handler that spills a 128-bit
     * value relative to an unaligned one faults inside the handler, which is
     * the hardest kind of fault to read. */
    virt_t sp = (handler_stack(me, a, tf) - sizeof(struct rt_sigframe)) & ~15ull;
    klock_tag(KLOCK_TAG_STEP + 0x36u);
    if (!uspace_can_write(sp, sizeof(struct rt_sigframe))) {
        (void)take(me, signo);
        return refuse_the_frame(sp, "written");
    }
    klock_tag(KLOCK_TAG_STEP + 0x32u);
    enter_handler(tf, me, a, signo, sp);
    klock_tag(KLOCK_TAG_STEP + 0x34u);
    /* Bounded, not masked: `SIG_COUNT` is 65, so a mask would fold every
     * real signal onto a wrong index — and the first version of this
     * reported "signal 0" for all forty-four of them. */
    sig.delivered++;
    sig.by_signal[signo < SIG_COUNT ? signo : 0u]++;
    return true;
}

void signal_restore_mask_later(uint64_t original) {
    struct thread_signals *me = mine();
    if (me != NULL) {
        me->saved_mask = original;
        me->restore_mask = true;
    }
}

/* Whether the way back to a program has nothing to do with signals for this thread: none it could be
 * given or ended by, no call to restart, no mask to put back. Then `signal_is_fatal`, `signal_deliver`
 * and `signal_finish_return` would each look and leave. */
bool signal_return_is_plain(void) {
    const struct thread_signals *me = mine();
    if (me == NULL) {
        return true;
    }
    if (me->restart || me->restore_mask || (me->forced != 0 && (me->pending & bit_of(me->forced)) != 0)) {
        return false;
    }
    return signal_deliverable_for(me, uspace_current()) == 0;
}

void signal_finish_return(struct trapframe *tf) {
    struct thread_signals *me = mine();
    if (me != NULL) {
        settle_interrupted(me, tf, true); /* no handler ran: the signal was nothing to it */
    }
    if (me != NULL && me->restore_mask) {
        me->blocked = me->saved_mask;
        me->restore_mask = false;
    }
}

int signal_return(struct trapframe *tf) {
    const struct rt_sigframe *frame = (const struct rt_sigframe *)(uintptr_t)tf->x[2];
    struct thread_signals *me = mine();
    /* **Read only where the process can read**: the frame is wherever its
     * stack pointer says, and a program that calls `rt_sigreturn` with `sp`
     * on an unmapped page had the kernel fault on it — a panic. A frame
     * that cannot be read ends the process, as a bad one does on Linux. */
    if (me == NULL || !uspace_can_read(tf->x[2], sizeof *frame)) {
        (void)refuse_the_frame(tf->x[2], "read");
        return KERR_FAULT;
    }
    if (frame->uc.pad != (SIGFRAME_COOKIE ^ (uint64_t)(uintptr_t)frame)) {
        /* The frame this handler must return through has been overwritten.
         * Restoring from it would hand ordinary code a register set that is
         * nearly right, which is far worse than stopping. */
        clobbered_frames++;
        kprintf("\nsignal: the frame at %llx was overwritten while a handler ran\n",
                (unsigned long long)(uintptr_t)frame);
        /* And the process ends: `rt_sigreturn` never steps past its own
         * `ecall`, so a refusal that returned would run it again for ever —
         * which a forged frame, not only a clobbered one, did. */
        (void)refuse_the_frame(tf->x[2], "restored");
        return KERR_FAULT;
    }
    me->blocked = frame->uc.uc_sigmask[0] & ~UNBLOCKABLE;
    tf->sepc = frame->uc.uc_mcontext.sc_regs.pc;
    for (uint32_t i = 1; i < 32u; i++) {
        tf->x[i] = frame->uc.uc_mcontext.sc_regs.x[i - 1u];
    }
    fp_restore(&frame->uc.uc_mcontext.sc_fpregs);
    return KERR_OK;
}

/* The busiest signal and how often it was delivered, for the report. A
 * normal run's busiest is `SIGURG` a dozen or two times — a runtime
 * preempting its own goroutines. */
void signal_busiest(uint32_t *signo, uint64_t *count) {
    uint32_t best = 0;
    for (uint32_t i = 1; i < SIG_COUNT; i++) {
        best = sig.by_signal[i] > sig.by_signal[best] ? i : best;
    }
    *signo = best;
    *count = sig.by_signal[best];
}

uint64_t signal_delivered(void) {
    return sig.delivered;
}

uint64_t signal_clobbered_frames(void) {
    return clobbered_frames;
}
