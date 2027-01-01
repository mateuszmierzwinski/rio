#include "core/deadlines.h"
#include "core/slotbits.h"
#include "core/waitmark.h"
#include "lib/kfmt.h"
#include "kernel/file.h"
#include "kernel/sched.h"

#include "arch/riscv/cache.h"
#include "arch/riscv/fp.h"
#include "arch/riscv/sbi.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/trap.h"
#include "core/kobject.h"
#include "core/console.h"
#include "arch/riscv/mmu.h"
#include "core/errno.h"
#include "core/fair.h"
#include "kernel/klock.h"
#include "kernel/mem.h"
#include "kernel/uspace.h"

static int sched_spawn_first(struct uproc *proc, const struct trapframe *frame, uint64_t sp, uint64_t *tid); /* below; used before it */

static bool sched_set_rt(uint32_t priority, bool round_robin); /* below; used before it */

/* The fair class's two aggregates, declared here because the thread
 * table's own helpers use them above their definitions. */
static uint64_t min_vruntime(void);
struct thread;
static void end_interest(struct thread *t);
static uint32_t total_weight(void);

/* 16 KiB of kernel stack per thread. A trap frame is 288 bytes and the
 * handlers nest shallowly, so this is generous — but a kernel stack that
 * overflows corrupts whatever is below it silently, and
 * `-Wframe-larger-than=1024` only bounds one frame at a time. */
#define KSTACK_PAGES 4u

/* A word written at the **lowest** address of every kernel stack, and
 * checked at every context switch.
 *
 * A kernel stack that overflows does not fault — the page below it is
 * ordinary memory belonging to something else, so the write lands and the
 * machine carries on with another thread's stack or a user page quietly
 * altered. That is indistinguishable, from user space, from locks that do
 * not work, and it gets more likely with more threads, which is exactly the
 * shape of the race this is looking for.
 *
 * The check is two loads and a compare on a path that already switches a
 * stack, so it stays in the build rather than being a debugging aid that
 * has to be re-added. */
#define KSTACK_CANARY 0x6b73746163616e21ull /* "kstacan!" */

/* A trap frame's size, which the layout above depends on. Checked against
 * the real struct so that adding a field to it cannot silently move the
 * stack top. */
#define FRAME_BYTES (sizeof(struct trapframe))

/* `THREAD_DYING` is the state between "this thread has ended" and "its slot
 * may be reused".
 *
 * **A thread that has ended is still standing on its kernel stack.** It has
 * to switch away before anything else may have its slot, and marking the
 * slot free at the moment of exit opened a window exactly that wide: another
 * hart calling `find_free_slot` could take the slot, allocate the new
 * thread a stack and fill in its `ksp` — and then the *exiting* thread,
 * still running, reached `yield_to_scheduler`, which writes the stack
 * pointer it is leaving into `threads[was].ksp`. That slot now belonged to
 * the new thread, so the new thread was resumed on the dead one's stack,
 * with the dead one's floating-point state.
 *
 * The code said so and believed otherwise: "`ksp` is written to a slot
 * nothing will read again". Nothing will read it again only once the slot
 * cannot be handed out, which is what this state is for. */
enum thread_state {
    THREAD_FREE = 0,
    THREAD_RUNNABLE,
    THREAD_RUNNING,
    THREAD_BLOCKED,
    THREAD_DYING,
    /* **Stopped by a signal, which is not the same as blocked.**
     *
     * A blocked thread is waiting for something that will happen — a
     * deadline, a futex, a child. A stopped one is waiting for `SIGCONT`,
     * which may never come, and it must not be woken by whatever it was
     * blocked on either: a process stopped in the middle of a sleep stays
     * stopped when the sleep expires. Keeping it a separate state is what
     * makes both of those true without a flag that every wake path has to
     * remember to check. */
    THREAD_STOPPED,
    /* **Frozen by the freezer** (`sched_freeze_all`, plan S1.3): paused
     * where it holds nothing, on its way back to user mode, invisibly to
     * its parent. Neither SIGCONT nor any wake ends it; only a thaw, or
     * SIGKILL. A state for the same reason as STOPPED, and a different one
     * so that a thaw never continues a stopped thread nor a SIGCONT thaws a
     * frozen one. */
    THREAD_FROZEN
};

/* A thread.
 *
 * `ksp` is where its kernel stack pointer was when it was switched away
 * from, which is the whole of a switch. `frame` is only used before it has
 * ever run: a new thread's initial register set lives at the base of its
 * own kernel stack, and `uspace_enter_frame` consumes it once. */
struct thread {
    uint64_t ksp;
    phys_t kstack;
    uint64_t tid;
    /* The hart that last ran it, for the pinning diagnostic above.
     * `SMP_MAX_HARTS` means "never run anywhere yet". */
    uint32_t last_hart;
    virt_t futex_addr;
    uint64_t futex_space;   /* whose address `futex_addr` is: 0 for a kernel key */
    uint32_t futex_bits;    /* which FUTEX_WAKE_BITSETs reach this wait */
    uint32_t futex_interest; /* the bucket + 1 of `futex_interest[]` this thread is counted in; 0: none */
    /* Where this thread's exit writes a 0 and wakes one futex waiter
     * (CLONE_CHILD_CLEARTID, set_tid_address); 0 for nowhere. */
    virt_t clear_tid;
    const void *wait_chan;  /* a kernel object being waited on; see sched.h */
    uint64_t futex_deadline;
    uint64_t deadline_woke_ns; /* when the tick found its deadline passed; 0: not woken by it */
    bool woken;
    bool stays_free; /* blocked in a wait made without the kernel lock: resumed, it does not take it (stage 3) */
    bool expecting; /* between `sched_wait_begin` and its sleep (core/waitmark.h) */
    bool futex_expected; /* inside a user futex wait, from before its look at the word to its end */
    /* Ended by another thread's `exit_group` (`sched_end_siblings`): it must
     * leave, never block or be resumed — **unless it holds something** (see
     * `holds`), and then it finishes first. See `leave_if_told_to_end`. */
    bool told_to_end;
    /* Locks and devices this thread holds state in (`sched_hold`): an XFS or
     * FAT lock taken or waited for as a writer, a device or a buffer cache.
     * A thread ended while it holds one never runs the release, and every
     * later take of that lock waits for ever — the 2026-12-16 load test's
     * `RWLOCK STUCK … readers 1` on the root volume, a board no file
     * operation could reach. */
    uint32_t holds;
    /* Why the freezer asks it to pause at its next return to user mode:
     * FREEZE_ALL (`sched_freeze_all`, hibernation) and FREEZE_ONE
     * (`sched_freeze_process`, the display's unplug), each let go by its
     * own thaw; it runs again when none is left. `stop_after_thaw` keeps a
     * SIGSTOP that came while it was frozen, for the thaw to honour. */
    uint8_t freeze;
    bool stop_after_thaw;
    /* The files its call acts on, each held once (`sched_use_file`). */
    struct file *uses[FD_USE_MAX];
    /* When and by whom this thread was made: evidence for K18's refusal
     * line (a thread found in a process whose exit had finished). */
    uint64_t spawned_ns;
    uint64_t spawned_by;
    bool owns_stack;
    struct thread_signals signals;
    struct uproc *proc;  /* the process this thread belongs to; NULL for a kernel thread */
    void (*entry)(void *); /* what a kernel thread runs; NULL for a program's */
    void *entry_arg;
    /* The fair class. `nice` is what a program sets, `weight` is what the
     * scheduler divides by, and `vruntime` is the clock that decides who
     * runs next — smallest first. The weight is kept beside the nice value
     * rather than looked up each time because it is read on every
     * scheduling decision and the nice value changes almost never. */
    int32_t nice;
    uint32_t weight;
    uint64_t vruntime;
    struct kobject object; /* its name and its place in the registry (plan K1) */
    uint64_t cpu_ns; /* time it has had a hart, charged as it leaves one */
    /* Which harts may run this thread, by **index** into the hart table and
     * not by hart id — the ids are the firmware's and on this board they
     * start at 1, so a mask of ids would be off by one against every other
     * per-hart array. Inherited at clone; all schedulable harts by default. */
    uint64_t harts;
    /* The real-time class. `rt_priority` of 0 means the fair class above —
     * one field for both the class and its priority, because "SCHED_FIFO at
     * priority 0" is not a thing and a separate enum would allow it to be
     * written down. 1..99 are real-time, higher first. */
    uint32_t rt_priority;
    bool rt_not_inherited; /* SCHED_RESET_ON_FORK */
    bool rt_round_robin; /* SCHED_RR rather than SCHED_FIFO */
    int32_t fair_policy; /* SCHED_OTHER, or BATCH or IDLE: remembered, not acted on */
    /* The floating-point registers, which are this thread's state as much
     * as the integer ones. Aligned because the save instructions address it
     * directly. */
    uint8_t fp[FP_AREA_BYTES] __attribute__((aligned(8)));
};

/* What a hart is doing.
 *
 * **Per hart, not global**, which is the whole difference between one core
 * and four: `current` used to be one variable, and two harts in the kernel
 * would each have believed they owned the same thread. The index is the
 * hart's position in the device tree's enumeration, because hart ids are
 * not 0..n-1 — on the target board they are an S7 at 0 and four U74s at
 * 1-4.
 *
 * `idle_ksp` is where the hart's own scheduling loop is suspended while a
 * thread runs on it. A thread gives the hart back by switching to it,
 * rather than picking the next thread itself: a thread that chose its own
 * successor could choose one another hart is already running. */
struct hartstate {
    uint64_t armed_at; /* `arming_changes` + 1 when this hart last armed its timer; 0: to be worked out again */
    uint32_t armed_for;    /* the thread it was armed for (its `current` then) */
    uint64_t armed_slice;  /* and that thread's slice's start */
    uint64_t armed_ns;     /* when: an answer stands a millisecond at most (the beat's hooks are not in the count) */
    uint64_t idle_ksp;
    /* Where the thread this hart last resumed continues: the return address
     * its last `context_switch` saved (the frame's first word). Read before
     * the switch, because once the thread runs that word is free stack. For
     * the stuck report (`describe_resumed`). */
    uint64_t resumed_ra;
    /* The process whose address space this hart has loaded. Checked before
     * each switch, because two processes are two `satp` values and a hart
     * that forgets to change it runs one process's code against another's
     * page tables. */
    struct uproc *loaded;
    /* This hart's loop holds no kernel lock between threads (stage 2d): what a thread that leaves it
     * goes by. A hart's own word: harts change over one by one after the option is read. */
    bool loop_free;
    uint32_t current;   /* SCHED_NO_THREAD when it is idle */
    uint64_t switches;
    uint64_t idle_ns; /* nanoseconds this hart had nothing to run, for /proc/stat */
    uint64_t joined_ns; /* when it entered the scheduler: before that it was neither busy nor idle */
    bool joined;
    /* In `wfi` with nothing to run. */
    bool idle;
    /* Running a thread with **no timer armed**, because when it was last
     * scheduled nothing else wanted the hart. Such a hart will run its
     * thread for ever unless something tells it the situation has changed —
     * it has no clock of its own to find out with. */
    bool untimed;
    bool backstop; /* the armed deadline is the idle timeout, not a real one */
    uint64_t past_armed_at; /* when this hart armed a deadline already behind the clock; 0 if none */
    uint64_t past_when;     /* the deadline it armed then */
    /* **Per hart, because a timer interrupt is per hart.** This was one
     * global: every hart's tick set it and whichever hart next returned to
     * user space consumed it. So a hart that had just been given a thread
     * could be preempted on another hart's tick, while the hart whose
     * quantum had actually expired kept running — the opposite of what the
     * tick is for. Nothing was corrupted, because the kernel lock serialises
     * it; it simply scheduled by the wrong hart's clock. */
    bool preempt_pending;
    /* When the running thread started its slice, so the scheduler knows
     * when it ends without a periodic clock to count. */
    uint64_t slice_started;
    /* The next time this hart must do housekeeping, or 0 for never. Only
     * hart 1 has one: deferred work, timer expiry for things that are not
     * threads, and later the frequency governor. Keeping it on one hart
     * means the others can be left completely alone. */
    uint64_t housekeeping;
} CACHE_ALIGNED;

#define SCHED_NO_THREAD 0xFFFFFFFFu

static struct thread threads[SCHED_MAX_THREADS];

/* **What each thread is doing, apart from the threads**: one byte each, 512
 * bytes in all. Every scan asks this first, and one of them (how many want to
 * run, for the slice) is made on every return to user mode. While the state
 * was a field, that scan read 512 entries of a kilobyte and more, a cache
 * miss each: a system call cost 21 us on the board with it, 10.5 without
 * (measured 2026-12-19). */
static uint8_t states[SCHED_MAX_THREADS];

static uint32_t slot_of(const struct thread *t) {
    return (uint32_t)(t - threads);
}

/* **Who wants a hart, counted as it changes** (2026-12-24). How many threads
 * are runnable or running, and their weights' sum, are asked at every return
 * to a program and every switch (the slice's length): two walks of the table
 * each time, 5 us with the kernel lock held, 20,000 times a second under
 * Firefox. Every change of a thread's state goes through `set_state`, which
 * keeps the three numbers. `counted_weight` is what a slot added, so a thread
 * record written over meanwhile cannot unbalance the sum. The tick compares
 * them with a walk now and then (`check_the_counts`) and says if they differ. */
static uint32_t wanting;        /* runnable or running */
static uint32_t waiting;        /* runnable */
static uint64_t wanting_weight; /* of the wanting */
static uint32_t counted_weight[SCHED_MAX_THREADS]; /* 0: the slot is not among the wanting */
static uint64_t count_drifts;

/* **The runnable, the wanting and the blocked as sets of bits** (2026-12-28, plan K4.2 stage 0), kept
 * by `set_state` with the counts above. The pick of a thread, the least virtual clock and every wake
 * walked all 512 slots for them with the kernel lock held; a walk of a set visits its members only,
 * in the same ascending order, so each loop does what it did. `minikern.schedscan` walks every slot
 * again (the loops still ask each slot's state, so the sets only spare them slots). */
static uint64_t runnable_bits[SLOTBITS_WORDS(SCHED_MAX_THREADS)];
static uint64_t wanting_bits[SLOTBITS_WORDS(SCHED_MAX_THREADS)];
static uint64_t blocked_bits[SLOTBITS_WORDS(SCHED_MAX_THREADS)];
static uint64_t expecting_bits[SLOTBITS_WORDS(SCHED_MAX_THREADS)]; /* begun a wait, not yet asleep */

/* **What each slot's thread sleeps for, in an array of its own**: a channel's address or a futex's,
 * written where a thread goes to sleep on one (and where a futex wait is moved). A wake looks here
 * before it looks at a thread: reading every blocked thread's record for each wake was a cache miss
 * a thread, 21 us a socket wake with a browser's hundred and fifty sleepers and a tenth of all the
 * time the kernel lock was held. **It errs one way only**: a slot may still hold what its thread
 * slept for last, and the thread's own record then decides; a thread asleep for X always has X here. */
static uint64_t sleeps_for[SCHED_MAX_THREADS];

/* **How many threads sleep, by what they sleep for** (a count a bucket of the key's hash), kept
 * where states change: a wake whose bucket is empty has nobody to wake and looks at no thread.
 * Most wakes are such (a socket's wake of a peer that is not waiting, the pollers' old key). A
 * shared bucket only means the look is made. `counted_in` is the bucket a slot is counted in, and
 * one more: 0 for none. */
#define SLEEP_BUCKETS 1024u
static uint16_t sleepers_in[SLEEP_BUCKETS];
static uint16_t counted_in[SCHED_MAX_THREADS];
static uint64_t wakes_asked, wakes_with_nobody;

static uint32_t sleep_bucket(uint64_t key) {
    return (uint32_t)((key * 0x9e3779b97f4a7c15ull) >> 54) & (SLEEP_BUCKETS - 1u);
}

static void count_the_sleeper(uint32_t slot, uint8_t state) {
    if (counted_in[slot] != 0u) {
        sleepers_in[counted_in[slot] - 1u]--;
        counted_in[slot] = 0;
    }
    if (state == THREAD_BLOCKED) {
        uint32_t b = sleep_bucket(sleeps_for[slot]);
        sleepers_in[b]++;
        counted_in[slot] = (uint16_t)(b + 1u);
    }
}

/* Whether anybody may be asleep for `key`: false is certain. */
static bool somebody_sleeps_for(uint64_t key) {
    wakes_asked++;
    if (sleepers_in[sleep_bucket(key)] != 0u) {
        return true;
    }
    wakes_with_nobody++;
    return false;
}
static uint64_t every_slot[SLOTBITS_WORDS(SCHED_MAX_THREADS)];
static bool walk_every_slot;

void sched_walk_every_slot(bool on) {
    slotbits_fill(every_slot, SCHED_MAX_THREADS);
    walk_every_slot = on;
}

/* The set to walk for `set`: itself, or every slot under the control. */
static const uint64_t *members_of(const uint64_t *set) {
    return walk_every_slot ? every_slot : set;
}

static uint32_t next_of(const uint64_t *set, uint32_t from) {
    return slotbits_next(members_of(set), SCHED_MAX_THREADS, from);
}

/* **A queue a hart, as the other way to run the fair class** (Matt, 2026-12-28: both ways built, to be
 * compared on a browser). With `minikern.runqueues=4` a runnable fair thread has a home hart: the one
 * it last ran on, unless that hart has two more to run than the least busy one, then that one. A hart
 * picks from its own home first and takes from all only when its own is empty, so no hart stands idle
 * while a thread waits. Real-time threads are picked from all, always: their order is absolute.
 * With one queue (the default) none of this is kept. */
static uint32_t run_queues = 1;
static uint64_t home_bits[SMP_MAX_HARTS][SLOTBITS_WORDS(SCHED_MAX_THREADS)];
static uint8_t home_of[SCHED_MAX_THREADS]; /* its home's hart index + 1 while it is in a home; 0: in none */
static uint32_t home_len[SMP_MAX_HARTS];
static uint64_t resumes, migrations, steals, pushes, wake_preempts;
static uint64_t rt_wake_preempts; /* a busy hart told to give way to a real-time thread just woken */
/* **Domains**: harts that share a cache are each other's neighbours, and a thread is moved inside a
 * domain before it is moved out of one. The JH7110 has one (four like harts under one second-level
 * cache), so this is all zeroes here; the queues look at it all the same. */
static uint8_t domain_of[SMP_MAX_HARTS];

void sched_set_run_queues(uint32_t queues) {
    run_queues = queues > 1u ? queues : 1u;
}

void sched_queue_counts(struct sched_queue_counts *out) {
    *out = (struct sched_queue_counts){run_queues, resumes, migrations, steals, pushes, wake_preempts};
}

static uint64_t placeable(const struct thread *t);
static struct hartstate harts[SMP_MAX_HARTS]; /* defined below, with what it is */

/* How much hart `h` has to run: its home's threads and the one it runs. */
static uint32_t load_of(uint32_t h) {
    return home_len[h] + (harts[h].current != SCHED_NO_THREAD ? 1u : 0u);
}

/* Whether hart `a` is a better place than hart `b` for a thread whose last hart was `preferred`: less
 * to run; then the same domain as the preferred one; then the lower index. */
static bool better_place(uint32_t a, uint32_t b, uint32_t preferred) {
    bool near_a = preferred < SMP_MAX_HARTS && domain_of[a] == domain_of[preferred];
    bool near_b = preferred < SMP_MAX_HARTS && domain_of[b] == domain_of[preferred];
    if (load_of(a) != load_of(b)) {
        return load_of(a) < load_of(b);
    }
    return near_a && !near_b;
}

/* The home for a thread that becomes runnable, **pushed to where it can run soonest**: its last hart
 * when that one has nothing to run (its cache is warm); else a hart with nothing to run, one of its
 * last hart's domain first; else its last hart, unless that one has two more to run than the least
 * busy, then that least busy one. Only harts it may run on. */
static uint32_t home_for(const struct thread *t, uint32_t preferred) {
    uint64_t may = placeable(t);
    uint32_t best = SMP_MAX_HARTS;
    bool can_stay = preferred < SMP_MAX_HARTS && harts[preferred].joined && ((may >> preferred) & 1u) != 0;
    if (can_stay && load_of(preferred) == 0u) {
        return preferred;
    }
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        if (harts[h].joined && ((may >> h) & 1u) != 0 && (best == SMP_MAX_HARTS || better_place(h, best, preferred))) {
            best = h;
        }
    }
    if (best == SMP_MAX_HARTS) {
        return smp_hart_index() < SMP_MAX_HARTS ? smp_hart_index() : 0u;
    }
    if (can_stay && load_of(best) != 0u && load_of(preferred) <= load_of(best) + 1u) {
        return preferred;
    }
    pushes += can_stay ? 1u : 0u;
    return best;
}

/* The slot leaves its home, and enters one when it becomes runnable: where it ran if it was running
 * (it gives its hart up and waits there), where it last ran if it wakes. */
static void keep_its_home(uint32_t slot, uint8_t state) {
    if (home_of[slot] != 0) {
        slotbits_drop(home_bits[home_of[slot] - 1u], slot);
        home_len[home_of[slot] - 1u]--;
        home_of[slot] = 0;
    }
    if (run_queues > 1u && state == THREAD_RUNNABLE) {
        uint32_t preferred = states[slot] == THREAD_RUNNING ? smp_hart_index() : threads[slot].last_hart;
        uint32_t home = home_for(&threads[slot], preferred);
        slotbits_put(home_bits[home], slot);
        home_len[home]++;
        home_of[slot] = (uint8_t)(home + 1u);
    }
}

static void keep_the_sets(uint32_t slot, uint8_t state) {
    keep_its_home(slot, state);
    slotbits_drop(runnable_bits, slot), slotbits_drop(wanting_bits, slot), slotbits_drop(blocked_bits, slot);
    if (state == THREAD_FREE) {
        slotbits_drop(expecting_bits, slot);
    }
    if (state == THREAD_RUNNABLE) {
        slotbits_put(runnable_bits, slot);
    }
    if (state == THREAD_RUNNABLE || state == THREAD_RUNNING) {
        slotbits_put(wanting_bits, slot);
    }
    if (state == THREAD_BLOCKED) {
        slotbits_put(blocked_bits, slot);
    }
}

/* **What a hart's timer was armed for, and whether that still holds** (2026-12-28, plan K4.2 stage 1).
 * `sched_arm_timer` answers from who wants a hart and with what weight and class, the sleepers'
 * deadlines, the running thread and its slice's start. What can make an armed answer wrong in a way
 * that matters moves this count: the threads that want a hart becoming two or more, or fewer than two
 * (a slice begins or ends to exist), a deadline entered, a change of a class. **Not every change of a
 * state** (it was, and under a browser no hart's answer stood for a microsecond: every way back to a
 * program worked it out again, a tenth of all the time the kernel lock was held): a slice armed for
 * yesterday's weights fires a little early or late, and the tick judges it by today's. A hart keeps
 * the count it armed at
 * (`armed_at`, plus one so that 0 is "not armed for anything known"); its own timer interrupt forgets
 * it. On the way back to a program, a hart whose count still stands need not work the answer out
 * again: it would be the same. The beat's hooks (network, alarms) are not in it: a hart is always
 * armed for the next beat, which looks at them. */
static uint64_t arming_changes;
static uint64_t armings_that_stood, armings_worked_out;
static uint64_t plain_returns, full_returns;
static bool every_return_in_full; /* the plain return is the default since 2027-01-01; minikern.fullreturn is the control */

void sched_every_return_in_full(bool on) {
    every_return_in_full = on;
}

void sched_return_counts(uint64_t *plain, uint64_t *full) {
    *plain = plain_returns, *full = full_returns;
}

/* **Where the run state is changed from, before it has a lock of its own** (plan K4.2, stage 2a). The
 * scheduler's lock will be taken at the calls that enter the scheduler; `set_state` is where every
 * change of the run state passes. Until each entry takes the lock, an entry marks itself
 * (`sched_entered` up, down on the way out) and `set_state` counts the changes that came from no
 * marked entry, with who called: the list of entries still to be marked. /proc/schedlock shows it;
 * the list empty under a browser and the gate is what lets the mark become the lock. */
#define UNMARKED_CALLERS 24u
static uint32_t sched_entered[SMP_MAX_HARTS];
static uint64_t marked_changes, unmarked_changes;
static struct {
    uint64_t caller, times;
} unmarked[UNMARKED_CALLERS];

static void note_unmarked(uint64_t caller) {
    unmarked_changes++;
    for (uint32_t i = 0; i < UNMARKED_CALLERS; i++) {
        if (unmarked[i].caller == caller || unmarked[i].caller == 0u) {
            unmarked[i].caller = caller, unmarked[i].times++;
            return;
        }
    }
}

/* **An entry made from inside another** would wait for itself once the mark is a lock that is not
 * taken twice. Each is counted with the entry it is (where its mark was laid down): the list of
 * entries to be split into "the caller's part" and "what is done with the lock held". */
static uint64_t nested_entries;
static uint64_t outermost[SMP_MAX_HARTS]; /* the entry that holds each hart's mark */
static struct {
    uint64_t entry, inside, times;
} nested[UNMARKED_CALLERS];

static void note_nested(uint64_t entry, uint64_t inside) {
    nested_entries++;
    for (uint32_t i = 0; i < UNMARKED_CALLERS; i++) {
        if ((nested[i].entry == entry && nested[i].inside == inside) || nested[i].entry == 0u) {
            nested[i].entry = entry, nested[i].inside = inside, nested[i].times++;
            return;
        }
    }
}

static uint32_t lock_report(char *out, uint32_t room);
static uint32_t waits_report(char *out, uint32_t room);
static uint32_t idle_report(char *out, uint32_t room);
static uint32_t lost_deadlines_report(char *out, uint32_t room);
static uint64_t ticks_without_the_lock, ticks_finished_under_it; /* timer ticks from a program served without the kernel lock, and those whose way back needed it */

uint32_t sched_lock_report(char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "marked_changes: %llu\nunmarked_changes: %llu\n",
                                          (unsigned long long)marked_changes, (unsigned long long)unmarked_changes);
    for (uint32_t i = 0; i < UNMARKED_CALLERS && unmarked[i].caller != 0u && at < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "unmarked: %llx %llu\n", (unsigned long long)unmarked[i].caller,
                                      (unsigned long long)unmarked[i].times);
    }
    at += at < room ? lock_report(out + at, room - at) : 0u;
    at += at < room ? waits_report(out + at, room - at) : 0u;
    at += at < room ? idle_report(out + at, room - at) : 0u;
    at += at < room ? lost_deadlines_report(out + at, room - at) : 0u;
    at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "ticks_without_the_kernel_lock: %llu\nticks_finished_under_it: %llu\n",
                                              (unsigned long long)__atomic_load_n(&ticks_without_the_lock, __ATOMIC_RELAXED),
                                              (unsigned long long)__atomic_load_n(&ticks_finished_under_it, __ATOMIC_RELAXED))
                    : 0u;
    at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "rt_wake_preempts: %llu\n", (unsigned long long)rt_wake_preempts) : 0u;
    at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "preempts_without_the_kernel_lock: %llu\n",
                                              (unsigned long long)sched_preempts_without_the_kernel_lock())
                    : 0u;
    at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "nested_entries: %llu\n", (unsigned long long)nested_entries)
                    : 0u;
    for (uint32_t i = 0; i < UNMARKED_CALLERS && nested[i].entry != 0u && at < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "nested: %llx inside %llx %llu\n",
                                      (unsigned long long)nested[i].entry, (unsigned long long)nested[i].inside,
                                      (unsigned long long)nested[i].times);
    }
    return at < room ? at : room;
}

/* An entry of the scheduler marks itself for as long as it runs: SCHED_ENTRY at its top, undone at
 * every way out of it. Where a thread is switched away from in the middle of one, the mark stays the
 * thread's: laid down before the switch and taken up again on whichever hart resumes it
 * (`switch_keeping_the_mark`). This is the shape the scheduler's lock will have. */
static uint32_t enter_mark(void) __attribute__((noinline));

/* **The scheduler's lock** (plan K4.2, stage 2a; docs/kernel/locking.md). A spinlock round the run
 * state: taken by the outermost entry of a hart, with the hart's interrupts off for as long as it is
 * held, never taken twice (an entry inside another only counts), its owner recorded. `stuck`
 * above nothing is what it is judged by. A waiter that has spun for two seconds says so once, by the count. */
#define SCHED_LOCK_STUCK_CYCLES 3000000000ull /* about 2 s of the U74's cycle counter */
static uint32_t sched_lock_owner; /* a hart's index and one; 0: free */
static bool irq_was_on[SMP_MAX_HARTS];
static uint64_t lock_takes, lock_contended, lock_stuck, lock_worst_wait;
/* **The longest the scheduler's lock was held, and by which entry** (plan K4.2, 2026-12-29): every
 * other hart that needs the run state spins for as long, some of them holding the kernel lock, and a
 * wait of 9.7 ms was seen with nothing to say who made it. Written by the holder as it lets go. */
static uint64_t lock_taken_at[SMP_MAX_HARTS], lock_worst_hold, lock_worst_hold_entry;
/* When a thread that slept inside its entry last came back on each hart, and how much of the
 * longest hold had gone by then: the part before is the scheduling loop's choice and the switch,
 * the part after the thread's own way out of its entry. */
static uint64_t came_back_at[SMP_MAX_HARTS], lock_worst_hold_before_return;
static uint64_t armed_by[SMP_MAX_HARTS], lock_worst_hold_before_arming_done; /* the same, up to the timer armed */
static uint64_t resumes_that_took_the_lock, loop_lock_takes, unload_waits, unload_waits_given_up;

static uint64_t cycles_now(void) {
    uint64_t now;
    __asm__ volatile("rdcycle %0" : "=r"(now));
    return now;
}

/* **A hart that has waited two seconds for the scheduler's lock says so on the raw console**: who
 * waits, who holds, the entry each of them is in, and whether either holds the kernel lock. A hart
 * stuck here has its interrupts off and answers no debugger; this line is all there is. At most
 * four a boot. */
static void say_who_is_stuck(uint32_t hart, uint64_t from) {
    uint32_t owner = __atomic_load_n(&sched_lock_owner, __ATOMIC_RELAXED);
    uint64_t v[6] = {hart, owner, 0, 0, klock_held() ? 1u : 0u, 0};
    if (__atomic_fetch_add(&lock_stuck, 1u, __ATOMIC_RELAXED) >= 4u) {
        return;
    }
    v[2] = from;
    if (owner != 0u && owner <= SMP_MAX_HARTS) {
        v[3] = outermost[owner - 1u];
        v[5] = sched_entered[owner - 1u];
    }
    klock_raw_report("SCHED LOCK STUCK: hart, holder+1, waiter called from, holder's entry, waiter has klock, holder's depth:", v, 6);
}

static void wait_for_the_lock(uint32_t hart) __attribute__((noinline));

static void wait_for_the_lock(uint32_t hart) {
    uint64_t from = (uint64_t)(uintptr_t)__builtin_return_address(0);
    uint64_t began = cycles_now(), waited = 0;
    uint32_t free = 0;
    bool said = false;
    __atomic_fetch_add(&lock_contended, 1u, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(&sched_lock_owner, &free, hart + 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        free = 0;
        waited = cycles_now() - began;
        if (!said && waited > SCHED_LOCK_STUCK_CYCLES) {
            said = true;
            say_who_is_stuck(hart, from);
        }
    }
    lock_worst_wait = waited > lock_worst_wait ? waited : lock_worst_wait;
}

static void take_the_lock(uint32_t hart) {
    uint64_t was;
    uint32_t free = 0;
    __asm__ volatile("csrrci %0, sstatus, 2" : "=r"(was) : : "memory");
    if (!__atomic_compare_exchange_n(&sched_lock_owner, &free, hart + 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        wait_for_the_lock(hart);
    }
    irq_was_on[hart] = (was & 2u) != 0;
    lock_takes++;
    lock_taken_at[hart] = cycles_now();
}

static void give_the_lock(uint32_t hart) {
    bool were_on = irq_was_on[hart];
    uint64_t held = cycles_now() - lock_taken_at[hart];
    if (held > lock_worst_hold) {
        lock_worst_hold = held;
        lock_worst_hold_entry = outermost[hart];
        lock_worst_hold_before_return = came_back_at[hart] > lock_taken_at[hart] ? came_back_at[hart] - lock_taken_at[hart] : 0;
        lock_worst_hold_before_arming_done = armed_by[hart] > lock_taken_at[hart] ? armed_by[hart] - lock_taken_at[hart] : 0;
    }
    __atomic_store_n(&sched_lock_owner, 0u, __ATOMIC_RELEASE);
    if (were_on) {
        __asm__ volatile("csrsi sstatus, 2" : : : "memory");
    }
}

static uint32_t enter_mark(void) {
    uint32_t hart = smp_hart_index();
    if (hart >= SMP_MAX_HARTS) {
        return 0;
    }
    if (sched_entered[hart] != 0u) {
        note_nested((uint64_t)(uintptr_t)__builtin_return_address(0), outermost[hart]);
    } else {
        take_the_lock(hart);
        outermost[hart] = (uint64_t)(uintptr_t)__builtin_return_address(0);
    }
    sched_entered[hart]++;
    return 0;
}

static bool holds_the_lock(uint32_t hart) {
    return __atomic_load_n(&sched_lock_owner, __ATOMIC_RELAXED) == hart + 1u;
}

/* For the kernel lock's order check (`klock_set_inner_lock_check`). */
bool sched_holds_its_lock(void) {
    uint32_t hart = smp_hart_index();
    return hart < SMP_MAX_HARTS && holds_the_lock(hart);
}

static void leave_mark(uint32_t *unused) {
    uint32_t hart = smp_hart_index();
    (void)unused;
    if (hart >= SMP_MAX_HARTS || sched_entered[hart] == 0u) {
        return;
    }
    sched_entered[hart]--;
    if (sched_entered[hart] == 0u && holds_the_lock(hart)) {
        give_the_lock(hart);
    }
}

static uint32_t lock_report(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "lock: %s\narmings_that_stood: %llu\narmings_worked_out: %llu\nlock_order_breaches: %u\nlock_takes: %llu\nlock_contended: %llu\nlock_stuck: %llu\n"
                                              "lock_worst_wait_cycles: %llu\nlock_worst_hold_cycles: %llu\nlock_worst_hold_entry: %llx\nlock_worst_hold_before_return: %llu\nlock_worst_hold_before_arming_done: %llu\n"
                                              "resumes_that_took_the_kernel_lock: %llu\n"
                                              "loop_kernel_lock_takes: %llu\nunload_waits: %llu\n"
                                              "unload_waits_given_up: %llu\n",
                                   "on, and no kernel lock across a switch",
                                   (unsigned long long)armings_that_stood, (unsigned long long)armings_worked_out,
                                   klock_order_breaches(), (unsigned long long)lock_takes,
                                   (unsigned long long)lock_contended, (unsigned long long)lock_stuck,
                                   (unsigned long long)lock_worst_wait, (unsigned long long)lock_worst_hold,
                                   (unsigned long long)lock_worst_hold_entry, (unsigned long long)lock_worst_hold_before_return,
                                   (unsigned long long)lock_worst_hold_before_arming_done,
                                   (unsigned long long)resumes_that_took_the_lock,
                                   (unsigned long long)loop_lock_takes, (unsigned long long)unload_waits,
                                   (unsigned long long)unload_waits_given_up);
}

void context_switch(uint64_t *save_sp, uint64_t load_sp);

/* **The scheduler's lock is handed across a switch** (plan K4.2, stage 2d, its first part): whoever
 * switches away holds it through the switch (the scheduling loop takes it for that; a thread leaves
 * from inside an entry, holding it already), and whoever arrives lets it go, or keeps it when it is
 * a thread arriving back inside its entry. Nobody can claim a thread whose stack a hart still
 * stands on, and that no longer rests on the kernel lock being held across the switch. */
static void arrive(uint32_t hart, uint32_t mine, bool were_on) {
    if (!holds_the_lock(hart)) {
        if (mine != 0u) {
            take_the_lock(hart); /* left before the lock was there to hand over */
        }
        return;
    }
    irq_was_on[hart] = were_on; /* this side's own, not the other's it arrived with */
    if (mine == 0u) {
        give_the_lock(hart);
    }
}

/* What a thread that runs for the first time does in place of the tail of `switch_keeping_the_mark`:
 * it arrived with the scheduling loop's hold and has no entry of its own. */
static void arrive_for_the_first_time(void) {
    uint32_t hart = smp_hart_index();
    if (hart < SMP_MAX_HARTS && holds_the_lock(hart)) {
        give_the_lock(hart);
    }
}

/* A switch, with the mark of whoever switches kept for when it is resumed (on any hart), and the hart
 * handed over unmarked: what runs next is another thread, or the scheduler's loop, with its own. */
static void switch_keeping_the_mark(uint64_t *save_sp, uint64_t load_sp) {
    uint32_t hart = smp_hart_index();
    uint32_t mine = sched_entered[hart];
    uint64_t entry = outermost[hart];
    bool were_on;
    if (!holds_the_lock(hart)) {
        take_the_lock(hart);
    }
    were_on = irq_was_on[hart];
    sched_entered[hart] = 0;
    context_switch(save_sp, load_sp);
    hart = smp_hart_index();
    arrive(hart, mine, were_on);
    sched_entered[hart] = mine, outermost[hart] = entry;
}





#define SCHED_ENTRY uint32_t sched_entry_mark __attribute__((cleanup(leave_mark), unused)) = enter_mark()

static void set_state(uint32_t slot, uint8_t state) __attribute__((noinline));

static void note_who_wants_a_hart(uint32_t slot, uint8_t state);

static void set_state(uint32_t slot, uint8_t state) {
    uint32_t hart = smp_hart_index();
    if (hart < SMP_MAX_HARTS && sched_entered[hart] != 0u) {
        marked_changes++;
    } else {
        note_unmarked((uint64_t)(uintptr_t)__builtin_return_address(0));
    }
    {
        uint32_t wanted_before = wanting;
        keep_the_sets(slot, state);
        count_the_sleeper(slot, state);
        note_who_wants_a_hart(slot, state);
        arming_changes += (wanted_before < 2u) != (wanting < 2u) ? 1u : 0u;
    }
    states[slot] = state;
    waiting += state == THREAD_RUNNABLE ? 1u : 0u;
}

/* The counts of who wants a hart, as `slot` leaves its old state for `state`. */
static void note_who_wants_a_hart(uint32_t slot, uint8_t state) {
    if (states[slot] == THREAD_RUNNABLE) {
        waiting--;
    }
    if (counted_weight[slot] != 0) {
        wanting--;
        wanting_weight -= counted_weight[slot];
        counted_weight[slot] = 0;
    }
    if (state == THREAD_RUNNABLE || state == THREAD_RUNNING) {
        counted_weight[slot] = threads[slot].weight == 0 ? FAIR_NICE0_WEIGHT : threads[slot].weight;
        wanting++;
        wanting_weight += counted_weight[slot];
    }
}

/* Harts the scheduler must not place work on.
 *
 * A hart is isolated so that something else can have it — a measurement that
 * must not be disturbed, or (later) a real-time thread that must not share.
 * It is a property of the *machine's configuration*, set once from the
 * command line, rather than something a thread can ask for: a thread asking
 * to be alone on a hart is affinity, and that is the mask above. */
static uint64_t isolated;

/* The harts a thread may actually be placed on: what it asked for, minus
 * what the machine has reserved. Computed rather than stored, so isolating a
 * hart takes effect on threads that already exist. */
static uint64_t placeable(const struct thread *t) {
    uint64_t want = t->harts == 0 ? ~0ull : t->harts;
    return want & ~isolated;
}

/* Whether a thread may be pinned to wherever it last ran.
 *
 * A diagnostic, not a policy: with it on, a thread stays on one hart for
 * its whole life while the other harts keep running other threads. That
 * separates "four harts executing user code at once" from "one thread's
 * state passing between harts" — and the second is where a context switch,
 * a trap frame, a saved `tp` and a hart's `satp` all live. §0's race needs
 * at least two harts; this says which of the two reasons it needs them
 * for. */
static bool pin_threads_where_they_ran;

void sched_pin_threads(bool on) {
    pin_threads_where_they_ran = on;
}

static bool may_run_here(const struct thread *t, uint32_t hart) {
    if (pin_threads_where_they_ran && t->last_hart != SMP_MAX_HARTS && t->last_hart != hart) {
        return false;
    }
    return (placeable(t) & (1ull << hart)) != 0;
}

void sched_set_isolated(uint64_t mask) {
    isolated = mask;
}


static void poke_idle_harts(void);

/* Whether this scheduler arms its own timer rather than riding a periodic
 * tick. See `sched_run`. */
static bool dynticks_wanted = true;

void sched_set_dynticks(bool on) {
    dynticks_wanted = on;
}

/* Threads refused because the table was full. Counted because a `clone` the
 * kernel refuses is not a slowdown to a Go runtime — it is fatal. */
static uint32_t spawn_failures;

uint32_t sched_spawn_failures(void) {
    return spawn_failures;
}
static struct hartstate harts[SMP_MAX_HARTS];
static volatile bool accepting_harts;
static volatile bool process_over;
static uint32_t idle_ticks;
static uint64_t sleeps;
static uint64_t late_total;
static uint64_t worst_late;
static bool deadlock_reported;
/* **One counter for threads and processes**, as on Linux: a process's first
 * thread has its pid, and no other thread's id is a pid. They were counted
 * apart, so `gettid() == getpid()`, how a program asks whether this is its
 * main thread, was false in the main thread and could be true in another. */
static uint64_t next_id = 1;

uint64_t sched_new_id(void) {
    return next_id++;
}

void sched_restart_ids(void) {
    next_id = 1;
}

static bool tracing;

void sched_set_trace(bool on) {
    tracing = on;
}

bool sched_tracing(void) {
    return tracing;
}

/* One line about one thread. Takes the slot rather than the thread so that
 * a line can name both a thread and who it is about. */
static void trace(const char *what, uint32_t slot, uint64_t detail) {
    if (!tracing) {
        return;
    }
    kprintf("sched: tid %llu %s %llx (%u live)\n", (unsigned long long)threads[slot].tid, what,
            (unsigned long long)detail, sched_live_threads());
}

/* Declared in switch.S. */
void context_switch(uint64_t *save_sp, uint64_t load_sp);
void uspace_enter_frame(struct trapframe *frame);

/* The hart this code is running on. */
static struct hartstate *me(void) {
    return &harts[smp_hart_index()];
}

/* The thread this hart is running, or NULL when it is between threads. */
/* Whether `sched_init` has run. Until then `harts` is all zeroes, and a
 * zero `current` reads as "running thread 0": the boot path, which has no
 * thread, would then block in `sched_wait_on` with nothing to resume it. */
static bool scheduler_initialised;

static struct thread *running_thread(void) {
    struct hartstate *h = me();
    if (!scheduler_initialised) {
        return NULL;
    }
    return h->current == SCHED_NO_THREAD ? NULL : &threads[h->current];
}

/* The stuck report's question about a holder hart (`klock_set_holder_detail`):
 * the thread it runs, where that thread resumed (`resumed_ra`, resolved with
 * `nm` against `minikern_board_elf`), its state and the futex address or
 * kernel object it last waited on. Read without the lock, which is stuck. */
static void describe_resumed(uint32_t at, uint64_t out[5]) {
    const struct hartstate *h = &harts[at];
    uint32_t t = h->current;
    const struct uproc *p;
    out[1] = h->resumed_ra;
    if (t >= SCHED_MAX_THREADS) {
        out[0] = ~0ull; /* idle: the lock is held by the scheduler loop itself */
        return;
    }
    out[0] = threads[t].tid;
    out[2] = (uint64_t)states[t];
    out[3] = threads[t].wait_chan != NULL ? (uint64_t)(uintptr_t)threads[t].wait_chan
                                          : (uint64_t)threads[t].futex_addr;
    p = threads[t].proc;
    out[4] = p != NULL ? (uint64_t)p->pid | (p->zombie ? 1ull << 32 : 0u) : 0u;
}

static bool is_kernel_thread(uint32_t slot) {
    return states[slot] != THREAD_FREE && threads[slot].entry != NULL;
}

/* The table emptied of every program's thread, and the harts running none: the scheduler's own part of
 * a new start (the first thread is spawned after it, an entry of its own). */
static void forget_every_program(void) {
    SCHED_ENTRY;
    klock_set_holder_detail(describe_resumed);
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (is_kernel_thread(i)) {
            continue; /* a driver's, from before there was an init */
        }
        kobject_unregister(&threads[i].object);
        end_interest(&threads[i]);
        threads[i] = (struct thread){0};
        set_state(i, THREAD_FREE);
    }
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        harts[i] = (struct hartstate){.current = SCHED_NO_THREAD};
    }
    scheduler_initialised = true;
    process_over = false;
    idle_ticks = 0;
    deadlock_reported = false;
    sleeps = 0;
    late_total = 0;
    worst_late = 0;
}

int sched_init(struct uproc *proc, const struct trapframe *frame, uint64_t sp, uint64_t *tid) {
    forget_every_program();
    /* The first thread is an ordinary one. It used to be the stack
     * `uspace_run` was called on, which made it the only thread that could
     * not be scheduled by another hart — and with four harts that
     * exception has to go. */
    return sched_spawn_first(proc, frame, sp, tid);
}

static uint32_t find_free_slot(void) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] == THREAD_FREE) {
            return i;
        }
    }
    return SCHED_MAX_THREADS;
}

/* Lays out a new thread's kernel stack, and says where its first trap frame
 * sits.
 *
 * **At the top, not the bottom.** `uspace_enter_frame` records the stack a
 * trap will land on as the frame's address plus its size, so a frame at the
 * base of the allocation gives the next trap 288 bytes and then lets it run
 * off the end into whatever was allocated before it. Putting the frame at
 * the top means that address *is* the top of the stack, which is what the
 * trap path expects everywhere else.
 *
 * Below it sits a `context_switch` frame whose return address is the
 * trampoline, so switching to this thread for the first time *returns into*
 * the trampoline — a thread that has never run and one that was preempted
 * are then resumed by the same instruction, with no special case in the
 * scheduler. */
/* Where a kernel stack is, as the kernel addresses it: through the direct
 * map. `kstack` stays the frame's physical address — that is what is freed
 * — and **the trap frame and `sscratch` must never be its identity alias**,
 * which a process's table does not have (step C); a trap on a user table
 * would then fault on its own stack. Callers test `kstack` for no stack. */
static uint64_t kstack_base(const struct thread *t) {
    return (uint64_t)(uintptr_t)mmu_phys_to_virt(t->kstack);
}

static struct trapframe *initial_frame_of(const struct thread *t) {
    return (struct trapframe *)(uintptr_t)(kstack_base(t) + KSTACK_PAGES * PAGE_SIZE - FRAME_BYTES);
}

static void prepare_stack(struct thread *t, const struct trapframe *frame, uint64_t sp,
                          bool is_child);

/* The first thing a new thread does. It is a C function so that the stack
 * layout above has an address to name, and it never returns: the thread
 * leaves through `sret`, and comes back only as a trap. */
/* A thread's first run under a loop that holds no kernel lock: the thread takes it for what is left
 * of its start, and arms the hart's timer as a resumed thread does. */
static void first_run_takes_the_lock(void) {
    if (!klock_held()) {
        (void)klock_enter();
        sched_arm_timer();
    }
}

static void thread_trampoline(void) {
    struct trapframe *frame;
    arrive_for_the_first_time();
    first_run_takes_the_lock();
    frame = initial_frame_of(running_thread());
    /* The kernel lock, which the scheduling loop was holding when it
     * switched here, must be given up **before** user mode: a hart that
     * entered user code still holding it would shut every other hart out of
     * the kernel until its next trap, which is the whole parallelism gone.
     * Every other path out of the kernel releases it in `trap_handle`; this
     * one has no trap to return from, so it does it itself. */
    trace("entering user mode at", me()->current, frame->sepc);
    /* **`fence.i` on the hart that is about to fetch, not only on the one
     * that wrote.**
     *
     * `fence.i` is per-hart. The loader issues one after writing a
     * program's code, which covers the hart that did the writing — and then
     * the thread may be entered on a different hart, whose instruction
     * cache can still hold stale lines for those physical pages. That is an
     * intermittent, hart-dependent failure, and it looked like one: the
     * same `rc list` printed its whole table on one boot and nothing at all
     * on the next.
     *
     * Here is the one place every thread passes through on its way to user
     * mode for the first time, so it is the one place this belongs. The
     * cost is a single instruction per thread start. */
    __asm__ volatile("fence.i" : : : "memory");
    trap_note_entering_user();
    klock_exit(true);
    uspace_enter_frame(frame);
}

/* The switch frame sits just below the initial trap frame, with `ra` pointing
 * at what the thread does first and the callee-saved registers zero (so a
 * walk of its calls ends there). 14 words is `context_switch`'s frame: ra,
 * s0..s11, and a word of padding to keep the stack 16-byte aligned. */
static void prepare_switch(struct thread *t, void (*first)(void)) {
    uint64_t *switch_frame = (uint64_t *)(uintptr_t)((uint64_t)(uintptr_t)initial_frame_of(t) - 112u);
    for (uint32_t i = 0; i < 14u; i++) {
        switch_frame[i] = 0;
    }
    switch_frame[0] = (uint64_t)(uintptr_t)first;
    t->ksp = (uint64_t)(uintptr_t)switch_frame;
}

static void prepare_stack(struct thread *t, const struct trapframe *frame, uint64_t sp,
                          bool is_child) {
    struct trapframe *initial = initial_frame_of(t);
    *initial = *frame;
    if (is_child) {
        initial->x[10] = 0;  /* a0: the child's half of clone's return */
    }
    initial->x[2] = sp;  /* the stack the caller gave it */
    prepare_switch(t, thread_trampoline);
}

/* **The slot's own stack again, when it has one.** A free slot keeps the
 * stack of the thread that ended there (`abandon`, `let_go_of`): control has
 * left it — that is what `THREAD_DYING` waits for — so it is the next
 * thread's to stand on. Allocating a new one every time leaked four pages a
 * thread, ~16 KiB for every short Go command. */
static int stack_for_slot(uint32_t slot, phys_t *stack) {
    if (threads[slot].owns_stack && threads[slot].kstack != 0) {
        *stack = threads[slot].kstack;
        return KERR_OK;
    }
    return mem_alloc_pages(KSTACK_PAGES, 1, stack);
}

/* Both spawns are the same work; the first thread differs only in that
 * `a0` is not forced to 0 — it is not returning from a `clone`. */
/* Gives a new thread its place in the registry, under its creator's name, as
 * on Linux, or its process's when the kernel starts it. */
static void register_thread(struct thread *t) {
    const struct thread *creator = running_thread();
    const char *name = creator != NULL ? creator->object.name : t->proc->name;
    (void)kobject_register(&t->object, KOBJ_THREAD, t->proc->pid, name);
}

/* A free slot and a kernel stack for it, its canary written. */
static int claim_slot(uint32_t *claimed, phys_t *stack) {
    uint32_t slot = find_free_slot();
    int rc;
    if (slot == SCHED_MAX_THREADS) {
        /* **Said once, with the number.** This is EAGAIN, and so are three
         * other refusals on the fork path; a userland sees only "resource
         * temporarily unavailable" and cannot tell them apart. Naming the
         * limit here is what turned four boots of guessing into one fact. */
        spawn_failures++;
        if (spawn_failures == 1u) {
            kprintf("sched: **all %u thread slots are in use**; no more can be started\n",
                    SCHED_MAX_THREADS);
        }
        return KERR_AGAIN;
    }
    rc = stack_for_slot(slot, stack);
    if (rc != KERR_OK) {
        return rc;
    }
    *(volatile uint64_t *)mmu_phys_to_virt(*stack) = KSTACK_CANARY;
    *claimed = slot;
    return KERR_OK;
}

#define FREEZE_ALL 1u /* sched_freeze_all */
#define FREEZE_ONE 2u /* sched_freeze_process */

/* What a new program thread takes from the thread that made it. */
static void inherit_from_the_creator(struct thread *t) {
    /* A new thread **inherits its creator's signal mask**, as the ABI
     * requires, and nothing else: not its pending signals, and not its
     * alternate stack, which is the creator's own memory and would be shared
     * if it were copied. A runtime sets a stack per thread for exactly that
     * reason. */
    {
        const struct thread_signals *parent = sched_current_signals();
        t->signals.blocked = parent != NULL ? parent->blocked : 0u;
    }
    /* **The nice value is inherited, as the ABI requires**, and the virtual
     * clock is placed rather than started at zero: a new thread with a clock
     * of zero is maximally behind every existing one and would take the
     * processor until it caught up — which is how a runtime that creates
     * threads in a burst would stall the threads already working. */
    {
        const struct thread *creator = running_thread();
        t->nice = creator != NULL ? creator->nice : 0;
        t->weight = fair_weight_of_nice(t->nice);
        t->vruntime = fair_start_vruntime(creator != NULL ? creator->vruntime : 0u, min_vruntime(), SCHED_SLICE_NS);
        t->harts = creator != NULL ? creator->harts : ~0ull;
        t->rt_priority = creator != NULL && !creator->rt_not_inherited ? creator->rt_priority : 0u;
        t->rt_round_robin = creator != NULL && !creator->rt_not_inherited && creator->rt_round_robin;
        /* A thread made by a paused process's thread pauses with it; a
         * forked child, another pid, would never be let go by its parent's thaw. */
        t->freeze |= creator != NULL && creator->proc == t->proc ? (uint8_t)(creator->freeze & FREEZE_ONE) : 0u;
    }
}

/* A freeze is on (`sched_freeze_all` to `sched_thaw_all`): a program's
 * thread made meanwhile is asked to freeze from its first return to user
 * mode, or it would run on while the freeze counted as complete. */
static bool freezer_on;

static int spawn(struct uproc *proc, const struct trapframe *frame, uint64_t sp, bool is_child,
                 uint64_t *tid) {
    SCHED_ENTRY;
    uint32_t slot = 0;
    phys_t stack = 0;
    int rc = claim_slot(&slot, &stack);
    if (rc != KERR_OK) {
        return rc;
    }
    threads[slot] = (struct thread){.kstack = stack,
                                    .tid = sched_threads_of(proc) == 0 ? proc->pid : sched_new_id(),
                                    .owns_stack = true,
                                    .last_hart = SMP_MAX_HARTS,
                                    .proc = proc,
                                    .freeze = freezer_on ? FREEZE_ALL : 0u,
                                    .spawned_ns = timer_ns(),
                                    .spawned_by = sched_current_tid()};
    inherit_from_the_creator(&threads[slot]);
    set_state(slot, THREAD_RUNNABLE);
    register_thread(&threads[slot]);
    prepare_stack(&threads[slot], frame, sp, is_child);
    /* A new thread is work that has just appeared, and an idle hart has no
     * clock to notice it with. */
    poke_idle_harts();
    *tid = threads[slot].tid;
    trace("created, entering at", slot, frame->sepc);
    return KERR_OK;
}

/* Kernel threads' ids: apart from the counter programs' come from, which
 * starts again so that init is 1. */
#define KERNEL_TID_FIRST (1ull << 40)

static void yield_to_scheduler(void);

/* What a kernel thread does first, on its own stack. */
/* A kernel thread whose work returned: ended, and off its stack for good. An entry of its own, so
 * that the thread's whole life is not one (the mark was held for as long as the thread ran, and hid
 * whatever it did). */
static void end_kernel_thread(struct thread *t) {
    SCHED_ENTRY;
    set_state(slot_of(t), THREAD_DYING); /* the loop frees the slot once off this stack */
    yield_to_scheduler();
}

static void kernel_thread_start(void) {
    struct thread *t;
    arrive_for_the_first_time();
    first_run_takes_the_lock();
    t = running_thread();
    t->entry(t->entry_arg);
    end_kernel_thread(t);
}

int sched_start_kernel_thread(const char *name, void (*fn)(void *), void *arg, uint32_t priority) {
    SCHED_ENTRY;
    static uint64_t started;
    uint32_t slot = 0;
    phys_t stack = 0;
    int rc;
    if (name == NULL || fn == NULL || priority > 99u) {
        return KERR_INVAL;
    }
    rc = claim_slot(&slot, &stack);
    if (rc != KERR_OK) {
        return rc;
    }
    threads[slot] = (struct thread){.kstack = stack,
                                    .tid = KERNEL_TID_FIRST + started++,
                                    .owns_stack = true,
                                    .last_hart = SMP_MAX_HARTS,
                                    .entry = fn,
                                    .entry_arg = arg,
                                    .spawned_ns = timer_ns(),
                                    .weight = fair_weight_of_nice(0),
                                    .vruntime = min_vruntime(),
                                    .harts = ~0ull,
                                    .rt_priority = priority};
    (void)kobject_register(&threads[slot].object, KOBJ_THREAD, 0, name);
    prepare_switch(&threads[slot], kernel_thread_start);
    set_state(slot, THREAD_RUNNABLE);
    poke_idle_harts();
    return KERR_OK;
}

static uint32_t refused_dying_spawns; /* threads not made because their process was exiting (K15) */
static uint32_t dead_space_refusals; /* threads not resumed because their tables were gone (K18) */
static void abandon(struct thread *t);
static int wait_on_held(const void *chan, uint64_t deadline_ns);
static void yield_held(void);
static bool set_affinity_held(uint64_t mask);
static void abandon_held(struct thread *t);
static bool on_a_hart(uint32_t slot);

/* Whether `p`'s address space still exists, for a thread about to be
 * resumed into it. Asked of zombies only: a live process always has its
 * tables, and one being built is not one a thread waits in. A zombie's are
 * gone once `uspace_destroy` ran (`built` false) — and a vfork child's are
 * its parent's, so the owner's must be alive too.
 *
 * **Why it exists**: four load-test hangs on 2026-12-16 stopped at the same
 * step — the hart's tag `0x3000_0000 + tid`, set just before the address
 * space is loaded, never followed by step 1. Loading a freed table takes the
 * kernel's own mappings away; the next fetch faults, and the fault path
 * loops with the kernel lock held (`KLOCK STUCK`, the holder a zombie's
 * thread). Every path that ends threads should make this impossible; this
 * is the check at the one place it would do the harm (docs/STABILITY.md K18). */
static bool space_is_alive(const struct uproc *p) {
    const struct uproc *owner;
    if (p == NULL || !p->zombie) {
        return true;
    }
    if (!p->built) {
        return false;
    }
    if (!p->shares_pt) {
        return true;
    }
    owner = uspace_by_pid(p->parent_pid);
    return owner != NULL && owner->built && owner->pt.root_phys == p->pt.root_phys;
}

static uint32_t kernel_table_resumes; /* exiting threads resumed on the kernel's table (K18) */

/* Whether slot `t` is the thread that made its process a zombie.
 *
 * **It outlives its own address space by design**: `uspace_exit` frees the
 * tables and then closes the process's descriptors, and a close can sleep in
 * the filesystem (the last close of a deleted file removes it, taking the
 * root volume's lock as a writer). Resumed from that sleep, it was handed its
 * freed tables — the load test's `KLOCK STUCK`, four times on 2026-12-16, and
 * the guard's "REFUSED tid 954 … pid 137 exited by tid 954" that named it
 * (docs/STABILITY.md K18). It has only kernel work left and never returns to
 * user mode, so it runs on the kernel's table. */
static bool is_the_exiting_thread(uint32_t t) {
    const struct uproc *p = threads[t].proc;
    return p != NULL && p->zombie && p->exited_by == threads[t].tid;
}

uint32_t sched_kernel_table_resumes(void) {
    return kernel_table_resumes;
}

/* Gives up a thread whose address space is gone, saying what it was — the
 * state, the end mark, the holds and the wait name how it got here. */
static void refuse_dead_space(uint32_t t) {
    struct thread *th = &threads[t];
    dead_space_refusals++;
    if (dead_space_refusals <= 8u) {
        kprintf("sched: REFUSED tid %llu of zombie pid %u: its tables are gone (built %d shares %d; "
                "told_to_end %d holds %u wait %p futex %llx)\n",
                (unsigned long long)th->tid, th->proc->pid, (int)th->proc->built, (int)th->proc->shares_pt,
                (int)th->told_to_end, th->holds, th->wait_chan, (unsigned long long)th->futex_addr);
        kprintf("sched:   spawned by tid %llu at %llu us; pid %u exited by tid %llu at %llu us\n",
                (unsigned long long)th->spawned_by, (unsigned long long)(th->spawned_ns / 1000u), th->proc->pid,
                (unsigned long long)th->proc->exited_by, (unsigned long long)(th->proc->exited_ns / 1000u));
    }
    abandon(th);
}

uint32_t sched_unended_siblings(const struct uproc *proc, bool report) {
    const struct thread *me_thread = running_thread();
    uint32_t n = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        const struct thread *th = &threads[i];
        if (th == me_thread || th->proc != proc || states[slot_of(th)] == THREAD_FREE || states[slot_of(th)] == THREAD_DYING ||
            th->told_to_end) {
            continue;
        }
        n++;
        if (report) {
            kprintf("exit: pid %u: tid %llu was not ended (state %d holds %u wait %p futex %llx on hart %d)\n",
                    proc->pid, (unsigned long long)th->tid, (int)states[slot_of(th)], th->holds, th->wait_chan,
                    (unsigned long long)th->futex_addr, (int)on_a_hart(i));
        }
    }
    return n;
}

uint32_t sched_dead_space_refusals(void) {
    return dead_space_refusals;
}

int sched_spawn(const struct trapframe *frame, uint64_t sp, uint64_t *tid) {
    /* The creator's process: a cloned **thread** shares everything. */
    const struct thread *me_thread = running_thread();
    struct uproc *proc = sched_current_proc();
    /* **Never a thread in a dying process.** One made after the exit ended
     * the siblings is one nothing marks and nothing waits for, and it is
     * resumed into the freed address space (K15). The syscall entry already
     * stops an ended thread; this refuses at the place the harm is done. */
    if ((me_thread != NULL && me_thread->told_to_end) || (proc != NULL && proc->zombie)) {
        refused_dying_spawns++;
        return KERR_AGAIN;
    }
    return spawn(proc, frame, sp, true, tid);
}

uint32_t sched_refused_dying_spawns(void) {
    return refused_dying_spawns;
}

int sched_spawn_in(struct uproc *proc, const struct trapframe *frame, uint64_t sp,
                   uint64_t *tid) {
    return spawn(proc, frame, sp, true, tid);
}

/* Makes the first thread, which unlike a cloned one keeps its `a0`. */
static int sched_spawn_first(struct uproc *proc, const struct trapframe *frame, uint64_t sp,
                      uint64_t *tid) {
    return spawn(proc, frame, sp, false, tid);
}

/* The channel a thread leaving a hart wakes: what `sched_await_siblings`
 * blocks on, woken by the scheduling loop of whichever hart let the thread
 * go. */
static uint8_t sibling_channel;

/* Whether any hart is running this slot, this moment.
 *
 * The **hart's** `current` is the authority, not the thread's state. Ending
 * a thread sets its state to `THREAD_DYING` while it is still executing on
 * a hart, so a test of the state would answer "no" about a thread that is
 * very much running — which is the whole reason this question has to be
 * asked separately. */
static bool on_a_hart(uint32_t slot) {
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        if (harts[h].current == slot) {
            return true;
        }
    }
    return false;
}

/* Sends one hart an interrupt although it is busy.
 *
 * `poke_idle_harts` deliberately skips a busy hart: an IPI costs 1499 ns and
 * a hart that is already working finds new work by itself. **Here that
 * reasoning is inverted**, which is why this is a separate function rather
 * than a relaxed condition in that one. The point is not to make work
 * visible but to make one named hart *stop*, and under dynamic ticks a hart
 * running user code may have no deadline armed at all — so left alone it
 * might not trap again until the idle backstop, a hundred milliseconds
 * away, or until the thread chose to make a syscall. */
static void poke_one_hart(uint32_t index) {
    const struct smp_hart *h = smp_hart(index);
    if (h == NULL || index == smp_hart_index()) {
        return;
    }
    (void)sbi_send_ipi(1ull, (uint64_t)h->id);
}

/* Makes whichever hart is running `slot` leave it at the first opportunity.
 *
 * Two halves, and both are needed. The flag is what the trap path reads on
 * its way back to user mode (`sched_take_preempt_request`); the interrupt is
 * what makes a trap happen at all. Setting the flag alone is what this
 * kernel used to do, and it made "it stops at its next return to user mode"
 * true only of a thread that was going to return anyway. */
static uint32_t leave_pokes;
static uint32_t told_to_leave; /* threads ended by an exit that left from a wait (`leave_if_told_to_end`) */
static uint32_t unbalanced_holds; /* a release with nothing held: a lock given by another thread than took it */

uint32_t sched_told_to_leave(void) {
    return told_to_leave;
}
static uint32_t sibling_wakes;
static uint32_t lock_handovers; /* explicit releases in the sibling wait (K17) */
static uint32_t await_loops;

static void make_it_leave(uint32_t slot) {
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        if (harts[h].current != slot) {
            continue;
        }
        harts[h].preempt_pending = true;
        poke_one_hart(h);
        leave_pokes++;
    }
}

/* Gives up a thread that is not on a hart.
 *
 * Its slot is free immediately, which is safe precisely because it is not
 * running: nothing will resume it, and a thread here *is* its slot — there
 * is no other reference by which it could be found again.
 *
 * **Its kernel stack stays with the slot**, for the next thread spawned
 * there (`stack_for_slot`); `sched_shutdown` frees what is left. */
/* A thread ends in the middle of a call: somebody else gives its files back. */
static void lose_its_files(struct thread *t) {
    for (uint32_t i = 0; i < FD_USE_MAX && t->uses[i] != NULL; i++) {
        file_lost(t->uses[i]);
        t->uses[i] = NULL;
    }
}

/* With the mark held already (`abandon` for who does not hold it). */
static void abandon_held(struct thread *t) {
    phys_t stack = t->kstack;
    bool owned = t->owns_stack;
    lose_its_files(t);
    kobject_unregister(&t->object);
    end_interest(t);
    *t = (struct thread){0}; /* no stale pointers left in it */
    set_state(slot_of(t), THREAD_FREE);
    t->kstack = stack;
    t->owns_stack = owned;
}

static void abandon(struct thread *t) {
    SCHED_ENTRY;
    abandon_held(t);
}

uint32_t sched_end_siblings(const struct uproc *proc) {
    SCHED_ENTRY;
    uint32_t ended = 0;
    struct thread *me_thread = running_thread();
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] == THREAD_FREE || states[i] == THREAD_DYING ||
            &threads[i] == me_thread) {
            continue;
        }
        if (threads[i].proc != proc) {
            continue;
        }
        if (on_a_hart(i)) {
            /* **Dying, not free.** It is standing on its kernel stack this
             * moment, and a free slot is one `find_free_slot` may hand to a
             * new thread while the old one is still on it. The hart running
             * it releases the slot itself, once the switch has actually left
             * the stack — and `make_it_leave` is what makes that switch
             * happen now rather than whenever the thread next traps. */
            set_state(i, THREAD_DYING);
            threads[i].told_to_end = true;
            make_it_leave(i);
        } else if (threads[i].holds != 0) {
            /* **Kept, to finish.** Asleep inside the kernel holding a lock or
             * a device: abandoning it would leave that held for ever. It runs
             * on to its next wait that holds nothing, or to its return to
             * user mode, and leaves there; the exit waits for it
             * (`siblings_left`). */
            threads[i].told_to_end = true;
        } else {
            abandon_held(&threads[i]);
        }
        ended++;
    }
    return ended;
}

/* How long to wait before looking again. The timer rounds deadlines to
 * 100 µs, so asking for less is asking for the same thing. */
#define SIBLING_LOOK_AGAIN_NS 100000ull

/* How long to wait in total. A thread that has been told to leave its hart
 * and has not done so in 50 ms is not slow, it is a kernel bug — and 50 ms
 * is long enough that no amount of ordinary lock contention reaches it. */
#define SIBLING_WAIT_LIMIT_NS 50000000ull

/* How long to wait for a sibling **kept to finish** what it holds
 * (`sched_end_siblings`): its device wait or its queue for a lock, which is
 * ordinary work and not a thread refusing to leave — milliseconds. Long, so
 * that in practice the exit never goes on to close the descriptors a kept
 * thread is still writing through; past it, the exit says so and keeps the
 * address space for the reap. */
#define KEPT_WAIT_LIMIT_NS 60000000000ull

/* Whether slot `i` is an ended sibling kept to finish what it holds
 * (`sched_end_siblings`): not on a hart, not yet gone. */
static bool kept_to_finish(uint32_t i) {
    return threads[i].told_to_end && states[i] != THREAD_FREE && states[i] != THREAD_DYING;
}

/* Whether any sibling of `proc` is kept to finish what it holds. */
static bool any_kept(const struct uproc *proc) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (threads[i].proc == proc && kept_to_finish(i)) {
            return true;
        }
    }
    return false;
}

/* Siblings the exit must still wait for: on a hart, or kept to finish. */
static uint32_t siblings_left(const struct uproc *proc) {
    uint32_t n = 0;
    const struct thread *me_thread = running_thread();
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (&threads[i] == me_thread || threads[i].proc != proc) {
            continue;
        }
        n += on_a_hart(i) || kept_to_finish(i) ? 1u : 0u;
    }
    return n;
}

/* Names what each hart still running a thread of `proc` last trapped on. */
static void report_harts_still_in(const struct uproc *proc) {
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        uint32_t slot = harts[h].current;
        if (slot < SCHED_MAX_THREADS && threads[slot].proc == proc &&
            &threads[slot] != running_thread()) {
            trap_report_hart(h);
        }
    }
}

/* How many threads have had to be waited off a hart, and the longest wait.
 *
 * These are what make the race's closing a measurement rather than an
 * assertion. The window used to be open and nothing reported it, which is
 * why the defect could be recorded as "has not been seen to fail" — a
 * sentence that says nothing about whether it fails. A non-zero count is
 * the kernel saying it caught a thread mid-flight. */
static uint32_t awaited_threads;
static uint64_t worst_await_ns;

void sched_await_detail(uint32_t *pokes, uint32_t *wakes, uint32_t *loops) {
    *pokes = leave_pokes;
    *wakes = sibling_wakes;
    *loops = await_loops;
}

void sched_await_report(uint32_t *threads_waited, uint64_t *worst_us) {
    if (threads_waited != NULL) {
        *threads_waited = awaited_threads;
    }
    if (worst_us != NULL) {
        *worst_us = worst_await_ns / 1000u;
    }
}

/* **Lets the kernel lock go once, explicitly**, so every hart queued for it
 * gets in before this one takes it back (the lock is a ticket lock: a new
 * take queues behind them).
 *
 * `sched_await_siblings` relied on its 100 µs wait making the hart idle,
 * which is what releases the lock — but when the deadline has already
 * passed by the time the scheduling loop looks (a busy loop pass is longer
 * than that), the waiting thread is runnable again at once and the hart
 * never idles. The sibling it waits for is then spinning for the lock on
 * another hart, and neither moves: `KLOCK STUCK`, the holder the exiting
 * process's own thread resumed into `sched_wait_on` (2026-12-16 load test,
 * docs/STABILITY.md K17). Waiting for kept siblings (K13), which need the
 * lock to finish, made it common. */
/* **The scheduler's lock is never held while the kernel lock is waited for**: the hart that has the
 * kernel lock may be waiting for the scheduler's, and each would wait for the other for ever (the
 * first boot with the lock stopped so, at the first exit that waited for a sibling). Given up for
 * the hand-over and taken again after it, by entries that call this with their mark held. */
static void let_the_lock_go_once(void) {
    uint32_t hart = smp_hart_index();
    bool mine = hart < SMP_MAX_HARTS && holds_the_lock(hart);
    bool held = klock_held();
    if (mine) {
        give_the_lock(hart);
    }
    klock_exit(held);
    if (held) {
        (void)klock_enter();
    }
    if (mine) {
        take_the_lock(hart);
    }
    lock_handovers++;
}

uint32_t sched_lock_handovers(void) {
    return lock_handovers;
}

uint32_t sched_await_siblings(const struct uproc *proc) {
    SCHED_ENTRY;
    struct thread *me_thread = running_thread();
    /* **What the caller was**, because the wait below will overwrite it.
     * `sched_wait_on` sets `THREAD_BLOCKED`, and this is reached on the
     * last-thread exit path by a caller that is already `THREAD_DYING` — a
     * dying thread that came back as merely blocked would be woken, resumed
     * and never have its slot released. The same lesson as
     * `sched_yield_now`: a state another path set is not this one's to
     * replace. */
    enum thread_state was = me_thread != NULL ? states[slot_of(me_thread)] : THREAD_FREE;
    uint64_t started = timer_ns();
    uint64_t until = started + SIBLING_WAIT_LIMIT_NS;
    uint32_t left = siblings_left(proc);
    awaited_threads += left;
    while (left != 0 && timer_ns() < until + (any_kept(proc) ? KEPT_WAIT_LIMIT_NS : 0u)) {
        /* **Blocked, not spun.** This hart holds the kernel lock, and a
         * sibling cannot reach the kernel to notice it has been ended until
         * that lock is free — so spinning here is a deadlock rather than a
         * wait. Yielding is not enough either: a thread that yields is
         * immediately the only runnable thread again, and the scheduling
         * loop hands it straight back without the lock having been
         * released. Blocking with a deadline is what makes the hart idle,
         * and an idle hart releases the lock. That is the one path that
         * lets the sibling in. */
        (void)wait_on_held(&sibling_channel, timer_ns() + SIBLING_LOOK_AGAIN_NS);
        if (me_thread != NULL && was != THREAD_RUNNING) {
            set_state(slot_of(me_thread), was);
        }
        let_the_lock_go_once();
        await_loops++;
        left = siblings_left(proc);
    }
    {
        uint64_t took = timer_ns() - started;
        worst_await_ns = took > worst_await_ns ? took : worst_await_ns;
    }
    if (left != 0) {
        report_harts_still_in(proc);
    }
    return left;
}

void sched_pause_in_exit(void) {
    SCHED_ENTRY;
    struct thread *me_thread = running_thread();
    enum thread_state was = me_thread != NULL ? states[slot_of(me_thread)] : THREAD_FREE;
    (void)wait_on_held(&sibling_channel, timer_ns() + SIBLING_LOOK_AGAIN_NS);
    if (me_thread != NULL && was != THREAD_RUNNING) {
        set_state(slot_of(me_thread), was);
    }
    let_the_lock_go_once();
}

/* A thread no hart is running, claimed for this one. The claim is the
 * state change: a thread marked RUNNING is owned by whichever hart marked
 * it, and under the kernel lock that is enough — two harts cannot both see
 * it RUNNABLE. Round-robin from one shared cursor, so harts do not all
 * start their search at the same thread and collide on it. */
/* **The thread whose virtual clock is furthest behind.**
 *
 * This is the whole of the fair class's decision. A thread's virtual clock
 * advances at a rate inversely proportional to its weight, so the smallest
 * one belongs to whoever has had least of the processor *for their weight* —
 * and picking it shares the machine in proportion to weight without any
 * thread being starved, because a thread that is passed over keeps its
 * clock while the others advance and becomes the smallest eventually and
 * unconditionally.
 *
 * The cursor survives as the tie-break. Equal clocks are the common case —
 * every thread of the same nice value that has run for the same time — and
 * breaking the tie by position rather than by index keeps the round-robin
 * behaviour the previous implementation had, instead of favouring whichever
 * thread happens to sit lowest in the table. */
/* A thread becoming runnable after not being so — new, woken, or its sleep
 * expired — placed relative to the threads already waiting.
 *
 * It must not simply keep the clock it had: a thread that slept for a second
 * is a second behind and would monopolise the processor until it caught up.
 * Nor may it take the minimum outright, which hands a thread that sleeps
 * repeatedly a fresh claim every time. `fair_wake_vruntime` does neither,
 * and the arithmetic is tested on the host. */
/* **A waking real-time thread evicts a lower-priority one immediately.**
 *
 * This is what makes the class real-time rather than merely preferred: the
 * latency that matters is from the wake to the first instruction, and
 * waiting for the running thread's slice to end would put a fair thread's
 * 1.5 ms in front of it. Every hart running something it outranks is marked
 * for preemption and poked; the poke is what reaches a hart that is running
 * untimed and would otherwise not look again until its next trap.
 *
 * Marked rather than switched, because a thread cannot be taken off a hart
 * from another hart — the preemption happens where it always does, on the
 * way back to user mode. */
static void preempt_for_rt(uint32_t slot) {
    uint32_t victim = SMP_MAX_HARTS;
    if (threads[slot].rt_priority == 0) {
        return;
    }
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        uint32_t running = harts[i].current;
        if (harts[i].joined && running == SCHED_NO_THREAD) {
            poke_idle_harts(); /* a hart with nothing to run takes it: nobody need give way */
            return;
        }
        if (harts[i].joined && threads[running].rt_priority < threads[slot].rt_priority &&
            (victim == SMP_MAX_HARTS || threads[running].rt_priority < threads[harts[victim].current].rt_priority)) {
            victim = i;
        }
    }
    if (victim != SMP_MAX_HARTS) {
        /* **One hart, and it is told**: the one running the least important thread. Before
         * 2026-12-29 every such hart was marked and only *idle* harts were poked, so with all four
         * busy in programs the woken thread waited for one of them to trap by itself: a real-time
         * sleeper was 30 ms late under a browser's start with no long hold anywhere (plan K4.2). */
        harts[victim].preempt_pending = true;
        poke_one_hart(victim);
        rt_wake_preempts++;
    }
}

#define WAKE_PREEMPT_NS 1000000ull /* how far behind the running thread a woken one must be to take its hart */

/* **A woken thread takes its home hart from a thread that is well ahead of it** (queues a hart only).
 * With one queue a woken thread runs when any of the four harts' threads gives way; in its home's
 * queue it would wait for that one hart's thread to end its slice, behind whatever computes there.
 * So the hart is asked to give way now, when the running thread's virtual clock is more than a
 * millisecond ahead of the woken one's. Fair threads only: real-time ones have their own rule. */
static void preempt_at_its_home(uint32_t slot) {
    uint32_t home = home_of[slot] != 0 ? home_of[slot] - 1u : SMP_MAX_HARTS;
    uint32_t running = home < SMP_MAX_HARTS ? harts[home].current : SCHED_NO_THREAD;
    if (run_queues <= 1u || running == SCHED_NO_THREAD || threads[slot].rt_priority != 0 ||
        threads[running].rt_priority != 0) {
        return;
    }
    if (threads[slot].vruntime + WAKE_PREEMPT_NS < threads[running].vruntime) {
        harts[home].preempt_pending = true;
        poke_one_hart(home);
        wake_preempts++;
    }
}

static void place_on_runqueue(uint32_t slot) {
    set_state(slot, THREAD_RUNNABLE);
    threads[slot].vruntime = fair_wake_vruntime(threads[slot].vruntime, min_vruntime(),
                                                SCHED_WAKE_CREDIT_NS);
    preempt_for_rt(slot);
    preempt_at_its_home(slot);
}

/* What the thread just ran, charged to its virtual clock.
 *
 * Done on the way *out* of the switch rather than on the way in, because
 * "how long did it run" is only known once it has stopped — and it is the
 * one place every exit path passes through, whether the thread yielded,
 * blocked, was preempted or ended. */
static void charge_vruntime(uint32_t slot, uint64_t started) {
    uint64_t now = timer_ns();
    uint64_t ran = now > started ? now - started : 0u;
    threads[slot].vruntime += fair_vruntime_delta(ran, threads[slot].weight);
    threads[slot].cpu_ns += ran;
    if (threads[slot].proc != NULL) {
        threads[slot].proc->cpu_ns += ran;
    }
}

/* What the thread in `slot` has run since it was last charged: 0 unless it
 * is on a hart now. */
static uint64_t running_since(uint32_t slot) {
    uint64_t now = timer_ns();
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        if (harts[h].current == slot && states[slot] == THREAD_RUNNING) {
            return now > harts[h].slice_started ? now - harts[h].slice_started : 0u;
        }
    }
    return 0u;
}

bool sched_thread_cpu_ns(uint64_t tid, uint64_t *ns) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] != THREAD_FREE && threads[i].tid == tid) {
            *ns = threads[i].cpu_ns + running_since(i);
            return true;
        }
    }
    return false;
}

uint64_t sched_process_cpu_ns(const struct uproc *p) {
    uint64_t ns = p != NULL ? p->cpu_ns : 0u;
    for (uint32_t h = 0; p != NULL && h < SMP_MAX_HARTS; h++) {
        uint32_t slot = harts[h].current;
        if (slot < SCHED_MAX_THREADS && threads[slot].proc == p) {
            ns += running_since(slot);
        }
    }
    return ns;
}

/* Whether a runnable thread in `slot` can be placed on this hart. */
static bool candidate(uint32_t slot, uint32_t hart) {
    return states[slot] == THREAD_RUNNABLE && may_run_here(&threads[slot], hart);
}

/* The highest-priority runnable real-time thread, or none.
 *
 * **Priority order, absolutely.** A real-time thread runs in preference to
 * every fair thread and to every lower-priority real-time one, for as long
 * as it wants to: that is what the class promises, and a kernel that mixed
 * it with proportional share would be promising something weaker. The cost
 * is that a runaway real-time thread can starve everything else, which is
 * the caller's responsibility and is why setting the class is privileged
 * everywhere it exists.
 *
 * Among equal priorities the cursor decides, which makes it round-robin for
 * `SCHED_RR` (those threads also get a quantum) and arrival-ordered enough
 * for `SCHED_FIFO`, whose threads run until they block. */
/* The runnable slots in the order a walk from the cursor round the table meets them, or
 * SCHED_NO_THREAD when the round is done. */
static uint32_t next_runnable(struct slotbits_round *r) {
    uint32_t i = slotbits_round_next(members_of(runnable_bits), SCHED_MAX_THREADS, r);
    return i < SCHED_MAX_THREADS ? i : SCHED_NO_THREAD;
}

static uint32_t claim_rt(uint32_t cursor, uint32_t hart) {
    uint32_t best = SCHED_NO_THREAD;
    uint32_t top = 0;
    struct slotbits_round round = slotbits_round_from(cursor);
    for (uint32_t i = next_runnable(&round); i != SCHED_NO_THREAD; i = next_runnable(&round)) {
        if (!candidate(i, hart) || threads[i].rt_priority == 0) {
            continue;
        }
        if (threads[i].rt_priority > top) {
            best = i;
            top = threads[i].rt_priority;
        }
    }
    return best;
}

/* The fair class's choice: the thread whose virtual clock is furthest
 * behind. */
/* The fair thread of hart `home`'s queue that hart `hart` may run and whose virtual clock is furthest
 * behind, or none. */
static uint32_t claim_from_home_of(uint32_t cursor, uint32_t home, uint32_t hart) {
    uint32_t best = SCHED_NO_THREAD;
    uint64_t least = 0;
    struct slotbits_round round = slotbits_round_from(cursor);
    for (uint32_t i = slotbits_round_next(home_bits[home], SCHED_MAX_THREADS, &round); i < SCHED_MAX_THREADS;
         i = slotbits_round_next(home_bits[home], SCHED_MAX_THREADS, &round)) {
        if (!candidate(i, hart) || threads[i].rt_priority != 0) {
            continue;
        }
        if (best == SCHED_NO_THREAD || threads[i].vruntime < least) {
            best = i;
            least = threads[i].vruntime;
        }
    }
    return best;
}

/* The same of this hart's own queue. */
static uint32_t claim_from_home(uint32_t cursor, uint32_t hart) {
    return claim_from_home_of(cursor, hart, hart);
}

/* **Pulled, selectively**: for a hart whose own queue is empty, the thread furthest behind in the
 * longest other queue it may take from, a queue of its own domain before another's; or none. */
static uint32_t claim_from_the_longest(uint32_t cursor, uint32_t hart) {
    uint32_t from = SMP_MAX_HARTS;
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        bool nearer = from != SMP_MAX_HARTS && domain_of[h] == domain_of[hart] && domain_of[from] != domain_of[hart];
        if (h != hart && home_len[h] != 0u &&
            (from == SMP_MAX_HARTS || home_len[h] > home_len[from] || (home_len[h] == home_len[from] && nearer))) {
            from = h;
        }
    }
    return from != SMP_MAX_HARTS ? claim_from_home_of(cursor, from, hart) : SCHED_NO_THREAD;
}

static uint32_t claim_fair(uint32_t cursor, uint32_t hart) {
    uint32_t best = run_queues > 1u ? claim_from_home(cursor, hart) : SCHED_NO_THREAD;
    uint64_t least = 0;
    struct slotbits_round round = slotbits_round_from(cursor);
    best = best == SCHED_NO_THREAD && run_queues > 1u ? claim_from_the_longest(cursor, hart) : best;
    if (best != SCHED_NO_THREAD) {
        return best;
    }
    for (uint32_t i = next_runnable(&round); i != SCHED_NO_THREAD; i = next_runnable(&round)) {
        if (!candidate(i, hart) || threads[i].rt_priority != 0) {
            continue;
        }
        if (best == SCHED_NO_THREAD || threads[i].vruntime < least) {
            best = i;
            least = threads[i].vruntime;
        }
    }
    return best;
}

static uint32_t claim_held(void) {
    static uint32_t cursor;
    uint32_t me_index = smp_hart_index();
    uint32_t best;
    /* An isolated hart takes nothing at all, which is what isolating it
     * means. It still idles in the scheduler rather than being parked, so it
     * can be given work again without being restarted. */
    if ((isolated & (1ull << me_index)) != 0) {
        return SCHED_NO_THREAD;
    }
    best = claim_rt(cursor, me_index);
    if (best == SCHED_NO_THREAD) {
        best = claim_fair(cursor, me_index);
    }
    if (best != SCHED_NO_THREAD) {
        cursor = (best + 1u) % SCHED_MAX_THREADS;
        steals += home_of[best] != 0 && home_of[best] - 1u != me_index ? 1u : 0u;
        resumes++;
        migrations += threads[best].last_hart != SMP_MAX_HARTS && threads[best].last_hart != me_index ? 1u : 0u;
        set_state(best, THREAD_RUNNING);
    }
    return best;
}

/* Wakes the harts that need to look again.
 *
 * Two kinds, and the second is easy to forget. An **idle** hart is asleep
 * in `wfi` and has no clock at all; it must be poked or it sleeps for ever.
 * A hart **running a thread with no timer** is not asleep, but it is in the
 * same position: it disarmed because nothing else wanted the hart, and now
 * something does. Without a poke it runs its thread until that thread makes
 * a syscall — which a tight loop never does.
 *
 * That second case is the spec's "or should preempt", and leaving it out
 * made a Go runtime hang on its own first thread: the thread ran, nothing
 * else could, and nothing was ever going to interrupt it.
 *
 * **Required, not an optimisation.** With a periodic tick an idle hart woke
 * a hundred times a second and noticed new work by accident; with dynticks
 * it has no timer at all, so the only thing that can end its `wfi` is
 * another hart telling it to look. A scheduler that makes a thread runnable
 * and does not poke is a scheduler whose thread may never run.
 *
 * Only harts that are actually idle, because an IPI is **1499 ns** on this
 * machine — thirty context switches — and poking a hart that is already
 * busy buys nothing at all (docs/scheduler-phase0.md). */
/* **One idle hart is told, not all of them** (the Firefox investigation, 2027-01-01: a browser's start took
 * 148,000 pokes and 125,000 timer interrupts where Linux takes 28,000 interrupts in all, and the idle harts,
 * each woken for one runnable thread, queued for the kernel lock to find nothing: six seconds of it in two
 * minutes). One thread made runnable needs one hart. The hart that leaves its idleness and still sees threads
 * waiting tells the next (`no_longer_idle`), so two wakes that picked the same hart lose nothing; and a hart
 * that runs with no timer is told only when no hart is idle, since an idle one takes the thread without
 * disturbing it. Asked for with `minikern.pokeone`: a browser's start was no quicker for it (6.7 s both ways), so
 * every idle and untimed hart is told, as before, until it is shown to gain. */
static bool poke_everyone = true;
static uint64_t pokes_of_one, pokes_of_all, pokes_passed_on;

void sched_poke_every_idle_hart(bool on) {
    poke_everyone = on;
}

void sched_poke_counts(uint64_t *one, uint64_t *all, uint64_t *passed_on) {
    *one = pokes_of_one, *all = pokes_of_all, *passed_on = pokes_passed_on;
}

/* The idle hart to tell, other than this one; SMP_MAX_HARTS when none is idle. */
static uint32_t an_idle_hart(void) {
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        if (harts[i].joined && harts[i].idle && i != smp_hart_index()) {
            return i;
        }
    }
    return SMP_MAX_HARTS;
}

static void poke_idle_harts(void) {
    uint64_t mask = 0;
    uint32_t base = 0, only = poke_everyone ? SMP_MAX_HARTS : an_idle_hart();
    bool any = false;
    pokes_of_one += only < SMP_MAX_HARTS ? 1u : 0u, pokes_of_all += only < SMP_MAX_HARTS ? 0u : 1u;
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        bool wants_looking = only < SMP_MAX_HARTS ? i == only : harts[i].idle || harts[i].untimed;
        if (!harts[i].joined || !wants_looking || i == smp_hart_index()) {
            continue;
        }
        {
            const struct smp_hart *h = smp_hart(i);
            if (h == NULL) {
                continue;
            }
            if (!any) {
                base = (uint32_t)h->id;
                any = true;
            }
            if (h->id >= base && h->id - base < 64u) {
                mask |= 1ull << (h->id - base);
            }
        }
    }
    if (any) {
        (void)sbi_send_ipi(mask, base);
    }
}

/* How long an idle hart will sleep before looking again, even though
 * nothing asked it to. See `sched_arm_timer`. */
#define IDLE_BACKSTOP_NS 100000000ull

/* Times the backstop fired on a hart that had work waiting — which means a
 * poke went missing, and the machine was saved by a timeout rather than by
 * being correct. */
static uint32_t missed_pokes;
static uint32_t lost_deadlines;

static void report_lost_deadline(const char *where, uint64_t soonest);
static bool armed_somewhere(uint64_t deadline);
static bool armed_covering(uint64_t deadline, uint32_t except);

uint32_t sched_missed_pokes(void) {
    return missed_pokes;
}

uint32_t sched_lost_deadlines(void) {
    return lost_deadlines;
}

/* **Arming behind the clock, measured rather than feared.** A deadline
 * computed earlier can be past by the time it is armed (a slice or beat that
 * has gone by), and the worry was that the comparator then never fires. The
 * counters say how often it happens, how far behind, and how long until the
 * timer interrupt actually arrived — the last being the whole question. */
static struct {
    uint64_t arms;
    uint64_t fired;
    uint64_t superseded;
    uint64_t worst_behind_ns;
    uint64_t worst_fire_ns;
    uint64_t behind_by_source_ns[3]; /* worst per source: slice, beat, sleeper */
} past_arm;

static uint64_t earliest_deadline(void);
static uint64_t housekeeping_deadline(const struct hartstate *h);

/* Which of `next_deadline`'s three sources produced `when`. */
static uint32_t deadline_source(const struct hartstate *h, uint64_t when) {
    if (when == earliest_deadline()) {
        return 2u;
    }
    return when == housekeeping_deadline(h) ? 1u : 0u;
}

static void note_past_arm(struct hartstate *h, uint64_t when) {
    uint64_t now = timer_ns_recent();
    uint32_t source;
    if (h->past_armed_at != 0 && when != h->past_when) {
        past_arm.superseded++; /* re-armed for something else before the tick */
        h->past_armed_at = 0;
    }
    if (when >= now) {
        return;
    }
    source = deadline_source(h, when);
    past_arm.arms++;
    past_arm.worst_behind_ns = now - when > past_arm.worst_behind_ns ? now - when
                                                                     : past_arm.worst_behind_ns;
    if (now - when > past_arm.behind_by_source_ns[source]) {
        past_arm.behind_by_source_ns[source] = now - when;
    }
    if (h->past_armed_at == 0) {
        h->past_armed_at = now;
        h->past_when = when;
    }
}

static void note_past_arm_fired(struct hartstate *h) {
    uint64_t took;
    if (h->past_armed_at == 0) {
        return;
    }
    took = timer_ns() - h->past_armed_at;
    h->past_armed_at = 0;
    past_arm.fired++;
    past_arm.worst_fire_ns = took > past_arm.worst_fire_ns ? took : past_arm.worst_fire_ns;
}

void sched_past_arms(struct sched_past_arm_report *out) {
    out->arms = past_arm.arms;
    out->fired = past_arm.fired;
    out->worst_behind_us = past_arm.worst_behind_ns / 1000u;
    out->worst_fire_us = past_arm.worst_fire_ns / 1000u;
    out->superseded = past_arm.superseded;
    for (uint32_t i = 0; i < 3u; i++) {
        out->worst_behind_by_source_us[i] = past_arm.behind_by_source_ns[i] / 1000u;
    }
}

uint64_t sched_affinity(void) {
    const struct thread *t = running_thread();
    return t != NULL ? placeable(t) : ~isolated;
}

/* Sets the running thread's affinity.
 *
 * Refused when the mask leaves nowhere to run, as Linux refuses it: a thread
 * pinned to a hart that does not exist, or to one the machine has reserved,
 * would simply never be chosen again — a hang that looks like the scheduler
 * losing a thread rather than like a bad argument. The caller is told
 * instead, and keeps the affinity it had. */
/* The thread `tid` names, or NULL; 0 is the caller. */
static struct thread *thread_named(uint64_t tid) {
    if (tid == 0) {
        return running_thread();
    }
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] != THREAD_FREE && threads[i].tid == tid && !is_kernel_thread(i)) {
            return &threads[i];
        }
    }
    return NULL;
}

bool sched_affinity_of(uint64_t tid, uint64_t *mask) {
    const struct thread *t = thread_named(tid);
    if (t != NULL) {
        *mask = placeable(t);
    }
    return t != NULL;
}

const char *sched_thread_name(void) {
    const struct thread *t = running_thread();
    return t != NULL ? t->object.name : "";
}

void sched_set_thread_name(const char *name) {
    struct thread *t = running_thread();
    if (t != NULL) {
        kobject_set_name(&t->object, name);
    }
}

const char *sched_name_of(uint64_t tid) {
    const struct thread *t = thread_named(tid);
    return t != NULL ? t->object.name : "";
}

bool sched_set_name_of(uint64_t tid, const char *name) {
    struct thread *t = thread_named(tid);
    if (t != NULL) {
        kobject_set_name(&t->object, name);
    }
    return t != NULL;
}

bool sched_describe_slot(uint32_t slot, struct sched_thread_info *out) {
    static const char *const state_names[] = {"free",    "runnable", "running",
                                         "blocked", "dying",    "stopped"};
    const struct thread *t = &threads[slot];
    if (slot >= SCHED_MAX_THREADS || states[slot_of(t)] == THREAD_FREE) {
        return false;
    }
    *out = (struct sched_thread_info){.tid = t->tid,
                                      .pid = t->proc != NULL ? t->proc->pid : 0,
                                      .hart = t->last_hart,
                                      .name = t->object.name,
                                      .state = state_names[states[slot_of(t)]],
                                      .running = states[slot_of(t)] == THREAD_RUNNING,
                                      .nice = t->nice,
                                      .rt_priority = t->rt_priority,
                                      .vruntime = t->vruntime,
                                      .cpu_ns = t->cpu_ns,
                                      .deadline_ns = states[slot_of(t)] == THREAD_BLOCKED ? t->futex_deadline : 0,
                                      .ksp = t->ksp,
                                      .user = initial_frame_of(t)};
    if (states[slot_of(t)] == THREAD_BLOCKED) {
        out->waits_on = t->wait_chan != NULL ? (uint64_t)(uintptr_t)t->wait_chan : t->futex_addr;
    }
    if (states[slot_of(t)] != THREAD_RUNNING && t->ksp >= kstack_base(t) &&
        t->ksp < kstack_base(t) + KSTACK_PAGES * PAGE_SIZE) {
        out->resumes_at = ((const uint64_t *)(uintptr_t)t->ksp)[0]; /* SW_RA, switch.S */
        out->resumes_fp = ((const uint64_t *)(uintptr_t)t->ksp)[1]; /* SW_S(0) */
    }
    return true;
}

uint64_t sched_thread_of(const struct uproc *p, uint32_t index) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        bool live = states[i] != THREAD_FREE && states[i] != THREAD_DYING;
        if (live && threads[i].proc == p && index-- == 0) {
            return threads[i].tid;
        }
    }
    return 0;
}

void sched_become_first_thread(void) {
    struct thread *t = running_thread();
    if (t != NULL && t->proc != NULL) {
        t->tid = t->proc->pid;
        kobject_set_name(&t->object, t->proc->name);
    }
}

bool sched_policy_of(uint64_t tid, struct sched_policy *out) {
    const struct thread *t = thread_named(tid);
    if (t == NULL) {
        return false;
    }
    *out = (struct sched_policy){.nice = t->nice, .rt_priority = t->rt_priority, .not_inherited = t->rt_not_inherited};
    out->policy = t->rt_priority == 0 ? t->fair_policy : (t->rt_round_robin ? SCHED_RR : SCHED_FIFO);
    return true;
}

/* A nice value, and the weight that follows from it. The virtual clock is
 * **left alone**: it records what the thread has had, and moving it would
 * give a fresh claim on the processor to whoever renices twice. */
static void set_nice(struct thread *t, int32_t nice) {
    SCHED_ENTRY;
    t->nice = fair_clamp_nice(nice);
    t->weight = fair_weight_of_nice(t->nice);
    set_state(slot_of(t), states[slot_of(t)]); /* counted anew with the new weight */
}

bool sched_set_policy_of(uint64_t tid, const struct sched_policy *want) {
    struct thread *t = thread_named(tid);
    bool round_robin = want->policy == SCHED_RR;
    if (t == NULL) {
        return false;
    }
    set_nice(t, want->nice);
    t->rt_not_inherited = want->not_inherited;
    if (want->rt_priority == 0) {
        t->fair_policy = want->policy;
    }
    if (want->rt_priority == t->rt_priority && round_robin == t->rt_round_robin) {
        return true;
    }
    if (t == running_thread()) {
        return sched_set_rt(want->rt_priority, round_robin);
    }
    arming_changes++;
    t->rt_priority = want->rt_priority;
    t->rt_round_robin = round_robin;
    return true;
}

/* Has a thread that is running where it no longer may give the hart up: a
 * hart alone with one thread has no tick to notice it by. */
static void leave_if_not_allowed(const struct thread *t) {
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        if (harts[h].current < SCHED_MAX_THREADS && &threads[harts[h].current] == t &&
            !may_run_here(t, h)) {
            harts[h].preempt_pending = true;
            poke_idle_harts();
        }
    }
}

bool sched_set_affinity_of(uint64_t tid, uint64_t mask) {
    SCHED_ENTRY;
    struct thread *t = thread_named(tid);
    uint64_t usable = mask & smp_running_mask() & ~isolated;
    if (t == NULL || t == running_thread()) {
        return t != NULL && set_affinity_held(mask);
    }
    if (usable == 0) {
        return false;
    }
    t->harts = mask & smp_running_mask();
    if (run_queues > 1u && states[slot_of(t)] == THREAD_RUNNABLE) {
        set_state(slot_of(t), THREAD_RUNNABLE); /* into a home it may run in */
    }
    leave_if_not_allowed(t);
    return true;
}

static bool set_affinity_held(uint64_t mask) {
    struct thread *t = running_thread();
    uint64_t exists = smp_running_mask(); /* a hart nobody runs on is a wait for ever */
    if (t == NULL || (mask & exists & ~isolated) == 0) {
        return false;
    }
    t->harts = mask & exists;
    if (run_queues > 1u && states[slot_of(t)] == THREAD_RUNNABLE) {
        set_state(slot_of(t), THREAD_RUNNABLE); /* into a home it may run in */
    }
    /* **Moved now, not at its next slice.** If this hart is no longer
     * allowed, the thread must leave it — otherwise a thread can pin itself
     * away from the hart it is running on and carry on running there, which
     * makes the call look as though it did nothing. */
    if (!may_run_here(t, smp_hart_index())) {
        yield_held();
    }
    return true;
}

bool sched_set_affinity(uint64_t mask) {
    SCHED_ENTRY;
    return set_affinity_held(mask);
}

/* The running thread's scheduling class and priority. */
/* **Stops every thread of a process, and resumes them.**
 *
 * `SIGSTOP` and `SIGCONT` are not deliverable to a handler — they act on
 * the process itself — so they are the scheduler's business rather than the
 * signal frame's. A thread that is running on another hart is marked and
 * poked; it stops at its next return to user mode, which is the same place
 * every other preemption happens.
 *
 * The stopped state is remembered across what the thread was doing: a
 * thread stopped while blocked on a sleep is `THREAD_STOPPED`, and when the
 * sleep expires it stays stopped, because the wake path moves `BLOCKED` to
 * `RUNNABLE` and this is neither. That is the whole reason it is a state
 * and not a flag.
 *
 * Returns how many threads it moved, so a caller can tell "stopped a
 * process" from "there was nothing to stop". */
uint32_t sched_stop_process(uint32_t pid) {
    SCHED_ENTRY;
    uint32_t moved = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (threads[i].proc == NULL || uspace_pid_of(threads[i].proc) != pid) {
            continue;
        }
        if (states[i] == THREAD_FREE || states[i] == THREAD_DYING ||
            states[i] == THREAD_STOPPED) {
            continue;
        }
        if (states[i] == THREAD_FROZEN) {
            threads[i].stop_after_thaw = true; /* it is not running: kept for the thaw */
            moved++;
            continue;
        }
        if (states[i] == THREAD_RUNNING) {
            /* On a hart now: marked **and interrupted**, so it stops on its
             * way out of a trap that happens because of this rather than
             * whenever one happened to be due. */
            make_it_leave(i);
        }
        set_state(i, THREAD_STOPPED);
        moved++;
    }
    if (moved != 0) {
        poke_idle_harts();
    }
    return moved;
}

bool sched_signal_pending(void) {
    const struct thread *t = running_thread();
    return t != NULL && signal_deliverable_for(&t->signals, t->proc) != 0;
}

/* Whether thread `i` is a live thread of process `pid`. */
static bool live_thread_of(uint32_t i, uint32_t pid) {
    return states[i] != THREAD_FREE && states[i] != THREAD_DYING &&
           threads[i].proc != NULL && uspace_pid_of(threads[i].proc) == pid;
}

/* The thread of `pid` to wake for `signo`: the first that does not block
 * it, or the first at all when every one does (it is the one that would
 * see `SIGKILL`'s and a stop's effect). SCHED_MAX_THREADS for none. */
static uint32_t thread_to_wake(uint32_t pid, uint32_t signo) {
    uint32_t first = SCHED_MAX_THREADS;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (!live_thread_of(i, pid)) {
            continue;
        }
        if (signal_wakes(&threads[i].signals, signo)) {
            return i;
        }
        first = first == SCHED_MAX_THREADS ? i : first;
    }
    return first;
}

/* **The process's pending set, not a thread's.** The signal waits there
 * until a thread with it unblocked takes it — at once, if one exists, which
 * is the thread woken here; otherwise the first to unblock it. Putting it
 * on the first thread instead lost it whenever that thread blocked it: a
 * Go program's main thread, a server's non-signal threads. */
bool sched_raise_on_process(uint32_t pid, uint32_t signo, struct sig_origin from) {
    SCHED_ENTRY;
    uint32_t i = thread_to_wake(pid, signo);
    if (i == SCHED_MAX_THREADS) {
        return false;
    }
    if (signal_dropped_by(&threads[i].signals, threads[i].proc, signo)) {
        return true;
    }
    signal_raise_shared(threads[i].proc, signo, from);
    /* A thread that is blocked or stopped has to be made runnable or the
     * signal waits for an event that a stopped process will not see. */
    if (states[i] == THREAD_BLOCKED || states[i] == THREAD_STOPPED ||
        (states[i] == THREAD_FROZEN && signo == SIGKILL)) {
        place_on_runqueue(i);
        poke_idle_harts();
    }
    return true;
}

bool sched_raise_on_thread(uint64_t tid, uint32_t signo, struct sig_origin from) {
    SCHED_ENTRY;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] == THREAD_FREE || threads[i].tid != tid || is_kernel_thread(i)) {
            continue;
        }
        if (signal_dropped_by(&threads[i].signals, threads[i].proc, signo)) {
            return true;
        }
        signal_raise_on(&threads[i].signals, signo, from);
        /* **Woken when it is sleeping and will take it**, as a signal ends
         * an interruptible sleep on Linux. Only pending, a thread parked in
         * `futex` with no deadline never ran its handler — and Go's
         * `syscall.Setuid` signals every thread and waits for each, so the
         * whole program stopped. A signal it blocks leaves it asleep. */
        if (states[i] == THREAD_BLOCKED && signal_wakes(&threads[i].signals, signo)) {
            place_on_runqueue(i);
            poke_idle_harts();
        }
        return true;
    }
    return false;
}

uint32_t sched_continue_process(uint32_t pid) {
    SCHED_ENTRY;
    uint32_t moved = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (threads[i].proc == NULL || uspace_pid_of(threads[i].proc) != pid) {
            continue;
        }
        if (states[i] == THREAD_FROZEN) {
            threads[i].stop_after_thaw = false; /* continued: the thaw lets it run */
            continue;
        }
        if (states[i] != THREAD_STOPPED) {
            continue;
        }
        if (threads[i].freeze) {
            set_state(i, THREAD_FROZEN); /* continued, but frozen until the thaw */
            moved++;
            continue;
        }
        /* Placed rather than given its old virtual clock: it has been
         * stopped for an unbounded time, and a thread that far behind would
         * take the processor until it caught up. */
        place_on_runqueue(i);
        moved++;
    }
    if (moved != 0) {
        poke_idle_harts();
    }
    return moved;
}

/* Puts the running thread in the real-time class, or takes it out.
 *
 * A priority of 0 returns it to the fair class, and its virtual clock is
 * **placed** rather than kept: a thread that has been real-time has not been
 * accumulating virtual time anybody can compare, so handing it back its old
 * clock would make it either immortal or instantly starved depending on how
 * long it was away.
 *
 * Entering the class **yields**, because the decision has already been
 * made by the time this returns: a thread that raises itself above the one
 * it is sharing a hart with should be running, and the way a thread gets
 * onto a hart here is by going through the scheduler. */
static bool sched_set_rt(uint32_t priority, bool round_robin) {
    struct thread *t = running_thread();
    if (t == NULL || priority > SCHED_RT_PRIORITY_MAX) {
        return false;
    }
    arming_changes++;
    t->rt_priority = priority;
    t->rt_round_robin = round_robin;
    if (priority == 0) {
        t->vruntime = fair_wake_vruntime(0, min_vruntime(), SCHED_WAKE_CREDIT_NS);
    }
    sched_yield_now();
    return true;
}

int32_t sched_nice_of(const struct uproc *proc) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] != THREAD_FREE && threads[i].proc == proc) {
            return threads[i].nice;
        }
    }
    return 0;
}

/* How many threads could run right now, counting the one that is. Two or
 * more is what makes a slice mean anything. */
/* Threads **waiting for a hart**, which is not the same question as
 * `runnable_count`: that one counts the running ones too, because it is
 * asked to decide whether the running thread has competition. A lost
 * wake-up is about work nobody has picked up, so it counts only the
 * waiting. Counting the running ones here made every idle hart's legitimate
 * timer interrupt look like a lost poke — 196 of them in a run that had
 * none. */
static uint32_t waiting_count(void) {
    return waiting;
}

/* The smallest virtual clock among threads that want to run, or 0 if none
 * do. A waking thread is placed relative to this, which is what stops it
 * either monopolising the processor to catch up or being handed a fresh
 * claim every time it sleeps. */
static uint64_t min_vruntime(void) {
    uint64_t least = 0;
    bool any = false;
    for (uint32_t i = next_of(wanting_bits, 0); i < SCHED_MAX_THREADS; i = next_of(wanting_bits, i + 1u)) {
        if (states[i] != THREAD_RUNNABLE && states[i] != THREAD_RUNNING) {
            continue;
        }
        if (!any || threads[i].vruntime < least) {
            least = threads[i].vruntime;
            any = true;
        }
    }
    return any ? least : 0;
}

/* What the runnable threads weigh between them, which is the denominator of
 * every slice. Saturated rather than allowed to wrap: 64 threads at the
 * heaviest weight is 5.6 million, far inside 32 bits, so this is a guard
 * against a corrupt weight rather than against arithmetic. */
static uint32_t total_weight(void) {
    return wanting_weight > 0xffffffffull ? 0xffffffffu : (uint32_t)wanting_weight;
}

static uint32_t runnable_count(void) {
    return wanting;
}

/* The counts against a walk of the table: a difference is a state changed
 * past `set_state`, counted (`/proc/klock`, `count_drifts`) and put right. */
static void check_the_counts(void) {
    uint32_t want = 0, wait = 0;
    uint64_t weight = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        bool wants = states[i] == THREAD_RUNNABLE || states[i] == THREAD_RUNNING;
        want += wants ? 1u : 0u;
        wait += states[i] == THREAD_RUNNABLE ? 1u : 0u;
        weight += wants ? counted_weight[i] : 0u;
        count_drifts += wants != (counted_weight[i] != 0) ? 1u : 0u;
    }
    count_drifts += want != wanting || wait != waiting || weight != wanting_weight ? 1u : 0u;
    wanting = want;
    waiting = wait;
    wanting_weight = weight;
}

uint64_t sched_count_drifts(void) {
    return count_drifts;
}

/* The soonest deadline any blocked thread is waiting for, or 0 when none
 * is. What an idle hart should set its timer to. */
/* Cycles spent in `earliest_deadline` and how many times it ran, for
 * `/proc/klock`: a full-table scan on every return to user is the suspect
 * for the 57 us average kernel-lock hold (docs/STABILITY.md K2). */
static uint64_t deadline_scan_cycles;
static uint64_t deadline_scans;

void sched_deadline_scan_cost(uint64_t *scans, uint64_t *cycles) {
    *scans = deadline_scans;
    *cycles = deadline_scan_cycles;
}

/* **Which slots may hold a sleeper with a deadline**: set where a thread
 * blocks with one (the three blocking paths, `note_deadline`), cleared by the
 * scan when the slot no longer does. A set bit may be stale; a missing one
 * would be a sleeper never woken, so every place that blocks with a deadline
 * sets it. Read and written under the kernel lock only.
 *
 * **Why**: `earliest_deadline` runs on every return to user (`sched_arm_timer`)
 * and walked all 512 thread slots (448 bytes each), 13.6 us a time and twice
 * per lock acquisition on average: 44 % of all kernel-lock hold time on an idle
 * QuokkaOS, whose dozen Go runtimes make ~3,400 syscalls a second. That held
 * pings to the board at ~400 ms (2026-12-16, docs/STABILITY.md K2). */
static uint64_t deadline_bits[(SCHED_MAX_THREADS + 63u) / 64u];

/* **How the soonest deadline is found** (plan K8.2): from a heap
 * (`core/deadlines.h`), or by the walk below when `minikern.deadlines=scan`
 * asks for what there was before, which is the control. The bitmap is kept
 * in both cases: it is what the walk reads and what the watchers of late
 * wakes read. */
_Static_assert(DEADLINES_SLOTS == SCHED_MAX_THREADS, "a sleeper is a thread slot");

static uint32_t deadlines_by = SCHED_DEADLINES_BY_HEAP;
static struct deadline_heap sleeper_heap;

void sched_set_deadlines(uint32_t how) {
    deadlines_by = how == SCHED_DEADLINES_BY_SCAN ? how : SCHED_DEADLINES_BY_HEAP;
}

uint32_t sched_deadlines(void) {
    return deadlines_by;
}

/* Whether a slot still sleeps until exactly `at`: what the heap asks of
 * every entry before it believes it. */
static bool still_sleeps_until(void *ctx, uint32_t slot, uint64_t at) {
    (void)ctx;
    return states[slot] == THREAD_BLOCKED && threads[slot].futex_deadline == at;
}

static void note_deadline(const struct thread *t, uint64_t deadline_ns) {
    uint32_t slot = (uint32_t)(t - threads);
    if (deadline_ns == 0 || slot >= SCHED_MAX_THREADS) {
        return;
    }
    arming_changes++;
    deadline_bits[slot / 64u] |= 1ull << (slot % 64u);
    if (deadlines_by == SCHED_DEADLINES_BY_HEAP) {
        deadline_heap_set(&sleeper_heap, slot, deadline_ns);
    }
}

/* A sleeper whose deadline has come, from the heap; DEADLINES_NONE when no
 * more are due. */
static uint32_t take_a_due_sleeper(uint64_t now) {
    return deadline_heap_take_due(&sleeper_heap, now, still_sleeps_until, NULL);
}

/* The soonest deadline among the slots one bitmap word marks, clearing the
 * bits of slots that no longer sleep with one. */
static uint64_t soonest_in_word(uint32_t w, uint64_t soonest) {
    uint64_t bits = deadline_bits[w];
    while (bits != 0) {
        uint32_t i = w * 64u + (uint32_t)__builtin_ctzll(bits);
        uint64_t at = threads[i].futex_deadline;
        bits &= bits - 1u;
        if (states[i] != THREAD_BLOCKED || at == 0) {
            deadline_bits[w] &= ~(1ull << (i % 64u));
            continue;
        }
        soonest = soonest == 0 || at < soonest ? at : soonest;
    }
    return soonest;
}

static uint64_t earliest_deadline(void) {
    uint64_t soonest = 0, began, ended;
    __asm__ volatile("rdcycle %0" : "=r"(began));
    if (deadlines_by == SCHED_DEADLINES_BY_HEAP) {
        soonest = deadline_heap_soonest(&sleeper_heap, still_sleeps_until, NULL);
    }
    for (uint32_t w = 0; deadlines_by == SCHED_DEADLINES_BY_SCAN && w < (SCHED_MAX_THREADS + 63u) / 64u; w++) {
        soonest = soonest_in_word(w, soonest);
    }
    __asm__ volatile("rdcycle %0" : "=r"(ended));
    deadline_scan_cycles += ended - began;
    deadline_scans++;
    return soonest;
}

/* Gives the hart back to its scheduling loop. The caller has already set
 * its own state, and the lock is held across the switch — handed on, in the
 * sense `klock.h` describes: the loop resumes owning what this thread
 * owned. */
/* Whether a thread's kernel stack still has room below it. Reported rather
 * than silently tolerated: the first overflow is the only honest moment to
 * say so, because everything after it is a consequence. */
static uint32_t stack_overflows;

/* Threads refused the processor because their saved stack pointer was not
 * in their own kernel stack. Always a bug, and never the thread's. */
static uint32_t bad_resumes;

uint32_t sched_bad_resumes(void) {
    return bad_resumes;
}

/* **Is this thread's saved stack pointer its own?** Asked on the way *in*,
 * which is the side nobody was checking.
 *
 * `slot_is_still_ours` asks the same question of the thread on its way out,
 * and that is where the slot-alias bug was caught. The other direction had
 * no check at all — and resuming a thread whose `ksp` points somewhere else
 * restores a register set from whatever is at that address. If that is a
 * kernel stack, the registers restored are a *kernel* context, and the
 * `sret` that follows puts a kernel program counter and a kernel stack
 * pointer into user mode. That is exactly the frame
 * `uspace_impossible_frames` caught once on the board: `sepc` inside the
 * kernel's own text, `sp` in its identity map, reported as a fault in user
 * code long after the switch that caused it.
 *
 * A thread that fails this is **not run**. The alternative is to run it and
 * watch the machine misbehave somewhere else, which is what has been
 * happening. */
/* The address space a thread is resumed in. A kernel thread has none, and an
 * exiting one may have outlived its own (`is_the_exiting_thread`): both do
 * kernel work only, on the kernel's table, and nothing is "loaded" then. */
static void load_the_space_of(struct hartstate *h, const struct thread *t) {
    bool gone = t->proc != NULL && !space_is_alive(t->proc);
    if (t->proc == NULL || gone) {
        uspace_release_address_space();
        h->loaded = NULL;
        kernel_table_resumes += gone ? 1u : 0u;
    } else if (h->loaded != t->proc) {
        /* **Recorded before it is loaded, and fenced** (stage 2d): a hart that takes a mapping away
         * changes the table, fences, then reads who has it loaded (`sched_harts_with_space`). Either
         * it sees this record, or its change came before this load and nothing stale is cached. */
        __atomic_store_n(&h->loaded, t->proc, __ATOMIC_SEQ_CST);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        uspace_adopt_address_space(t->proc);
    }
}

static bool resume_is_sane(uint32_t t) {
    uint64_t base = kstack_base(&threads[t]);
    uint64_t sp = threads[t].ksp;
    /* **Is anybody else already running it?**
     *
     * Two harts in one thread is the shape of every symptom this race has:
     * both restore the same register set, both run the same code, and their
     * writes to the thread's own memory interleave — which from outside is a
     * computation that produced a number nobody computed. The claim is made
     * under the kernel lock and should make this impossible, which is
     * exactly why it is worth asserting rather than assuming. */
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        if (h == smp_hart_index() || harts[h].current != t) {
            continue;
        }
        bad_resumes++;
        kprintf("\nsched: **tid %llu is already running on hart %u** (this is hart %u)\n",
                (unsigned long long)threads[t].tid, h, smp_hart_index());
        return false;
    }
    if (base == 0) {
        return true; /* the canary has already reported this one */
    }
    if (sp > base && sp <= base + KSTACK_PAGES * PAGE_SIZE) {
        return true;
    }
    bad_resumes++;
    kprintf("\nsched: **tid %llu cannot be resumed**: ksp %016llx is not in its stack"
            " [%016llx, %016llx) — state %u\n",
            (unsigned long long)threads[t].tid, (unsigned long long)sp,
            (unsigned long long)base, (unsigned long long)(base + KSTACK_PAGES * PAGE_SIZE),
            (unsigned)states[t]);
    return false;
}

static void check_kernel_stack(uint32_t t) {
    if (threads[t].kstack == 0 ||
        *(volatile uint64_t *)(uintptr_t)kstack_base(&threads[t]) == KSTACK_CANARY) {
        return;
    }
    stack_overflows++;
    kprintf("sched: **tid %llu overflowed its kernel stack** (%u pages)\n",
            (unsigned long long)threads[t].tid, KSTACK_PAGES);
    threads[t].kstack = 0; /* say it once per thread */
}

uint32_t sched_stack_overflows(void) {
    return stack_overflows;
}

/* Threads found to be standing on a stack that is no longer theirs. */

static uint32_t slot_aliases;

uint32_t sched_slot_aliases(void) {
    return slot_aliases;
}

/* The invariant that matters when a thread saves its stack pointer: **the
 * slot it is about to write into is still its own**.
 *
 * If another hart has taken the slot — because it was marked free too early
 * — then writing `ksp` there hands the dead thread's stack to the live
 * thread that now owns the slot, and the machine carries on with two
 * different ideas of what is running. The check is one comparison: the
 * stack pointer this thread is using must lie inside the kernel stack the
 * slot records, and a reused slot has a different allocation. */
static bool slot_is_still_ours(uint32_t was) {
    uint64_t sp;
    uint64_t base = kstack_base(&threads[was]);
    __asm__ volatile("mv %0, sp" : "=r"(sp));
    if (threads[was].kstack == 0) {
        return true; /* the canary already reported this one */
    }
    return sp > base && sp <= base + KSTACK_PAGES * PAGE_SIZE;
}

/* A thread resumed by a loop that holds no kernel lock (stage 2d): it takes the lock for the rest
 * of what it was doing in the kernel, never while it holds the scheduler's (`let_the_lock_go_once`
 * says why), and arms this hart's timer, which the loop used to do for it under the lock. */
static void back_under_the_kernel_lock(void) {
    uint32_t hart = smp_hart_index();
    bool mine = hart < SMP_MAX_HARTS && holds_the_lock(hart);
    if (mine) {
        give_the_lock(hart);
    }
    (void)klock_enter();
    resumes_that_took_the_lock++;
    if (mine) {
        take_the_lock(hart);
    }
    sched_arm_timer();
}

static void yield_to_scheduler(void) {
    struct hartstate *h = me();
    uint32_t was = h->current;
    if (!slot_is_still_ours(was)) {
        slot_aliases++;
        kprintf("sched: **slot %u is no longer the stack this thread is on**\n", was);
    }
    check_kernel_stack(was);
    /* The floating-point registers go with the thread. Saved here, where
     * the thread stops running, and restored where it starts again. */
    fp_save(threads[was].fp);
    h->current = SCHED_NO_THREAD;
    h->switches++;
    {
        /* What the thread was doing is what it goes on doing when it is back:
         * without this the rest of a call that slept (a filesystem's work
         * after a device wait) was counted as "a thread being resumed". */
        uint64_t doing = klock_tag_now();
        if (h->loop_free && klock_held()) {
            klock_exit(true); /* the scheduler's lock, held through the switch, is what guards this stack now */
        }
        switch_keeping_the_mark(&threads[was].ksp, h->idle_ksp);
        if (threads[was].stays_free) {
            return; /* it went to sleep without the kernel lock and goes on without it (`sched_futex_wait_user_free`) */
        }
        if (!klock_held()) {
            back_under_the_kernel_lock(); /* resumed by a hart whose loop holds none */
        }
        klock_tag(doing);
    }
}

/* This hart has stopped running a thread: releases the slot if the thread
 * ended, and says so if anybody is waiting for it to.
 *
 * The slot is released **here and not where the thread ended**, which is
 * the whole of `THREAD_DYING`: control has to have left the thread's kernel
 * stack first, or another hart may hand the slot to a new thread while the
 * old one is still standing on it.
 *
 * The wake is for `sched_await_siblings`, and it is **only for a thread
 * that ended**. Waking on every switch instead — which is where this
 * started — keeps the waiting thread runnable continuously, so the hart
 * never idles, and an idle hart is the only thing that releases the kernel
 * lock. The hart that needs that lock is the one with the thread to let go,
 * so the result was not a slow wait but a livelock: measured, the wait
 * never completed at all. */
/* A zombie's last thread has left its hart: the parent may reap it now
 * (`sched_threads_of` is 0), so wake it rather than leave it to its 1 s
 * recheck. Exit wakes the parent too, but then the exiting thread is still
 * on its hart and the zombie is not yet reapable. */
static void wake_the_reaper(struct uproc *p) {
    if (p != NULL && p->zombie && sched_threads_of(p) == 0) {
        uspace_became_reapable(p);
    }
}

/* An idle hart gives up the address space it last ran, before it waits.
 *
 * **A hart in `wfi` still runs kernel code** — the housekeeping beat, a
 * device interrupt — and it runs it on whatever `satp` it holds. Lazily
 * keeping the last process's table loaded meant that table could be
 * destroyed underneath an idle hart: `uspace_destroy` clears the kernel's
 * entries out of it and frees it, and the beat's next miss in the TLB then
 * walked a table with no direct map. That is the `dwmac_poll` fault loop
 * the board printed 2,621 times after a forked child exited. The cost is
 * one `satp` write when the hart wakes to run that process again. */
static void unload_before_idling(struct hartstate *h) {
    if (h->loaded != NULL) {
        uspace_release_address_space();
        h->loaded = NULL;
    }
}

bool sched_space_is_elsewhere(const struct uproc *p) {
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        const struct uproc *there = harts[i].loaded;
        if (i != smp_hart_index() && there != NULL && there->pt.root_phys == p->pt.root_phys) {
            return true;
        }
    }
    return false;
}

uint64_t sched_harts_with_space(const struct uproc *p) {
    uint64_t mask = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST); /* after the caller's change of the table: see `load_the_space_of` */
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        const struct uproc *there = harts[i].loaded;
        if (i != smp_hart_index() && there != NULL && there->pt.root_phys == p->pt.root_phys &&
            smp_hart(i) != NULL && smp_hart(i)->id < 64u) {
            mask |= 1ull << smp_hart(i)->id;
        }
    }
    return mask;
}

/* **A hart between two threads may still have a table loaded that is about to be freed** (stage 2d:
 * its loop holds no kernel lock any more, so this caller's hold does not keep it out). Such a hart
 * is microseconds from loading another table or the kernel's, and never waits for the kernel lock
 * with one loaded (`loop_takes_the_lock`), so it is waited for. False when it did not move in time
 * (a hart that is not running its loop: parked, or not started). */
#define UNLOAD_WAIT_CYCLES 300000000ull /* about 0.2 s */

static bool waited_for_it_to_unload(const struct hartstate *other, const struct uproc *p) {
    uint64_t began = cycles_now();
    if (other == me()) {
        return false;
    }
    unload_waits++;
    while (__atomic_load_n(&other->loaded, __ATOMIC_SEQ_CST) == p) {
        if (cycles_now() - began > UNLOAD_WAIT_CYCLES) {
            unload_waits_given_up++;
            return false;
        }
    }
    return true;
}

void sched_forget_address_space(const struct uproc *p) {
    struct hartstate *h = me();
    if (h->loaded == p) {
        uspace_release_address_space();
    }
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        if (harts[i].loaded == p && !waited_for_it_to_unload(&harts[i], p)) {
            harts[i].loaded = NULL;
        }
    }
}

/* One hart's scheduling loop: claim a thread, run it, repeat until the
 * process is over.
 *
 * Every hart runs this, including the one that started the process — which
 * is why there is no special case for the first thread any more. A hart
 * with nothing to claim waits for an interrupt with the lock released,
 * because the thing that will give it work is another hart inside the
 * kernel.
 *
 * Runs to 28 lines: the claim, the switch and the idle wait are one
 * sequence whose middle cannot be named honestly — "run_the_thread" would
 * hide that control leaves and comes back on the same line (Rule 11,
 * Naming). */
/* ── parking the other harts (hibernation, S1.4 and S1.5) ─────────────── */

/* While one hart takes a snapshot, every other one stops in the firmware,
 * outside any thread and holding no ticket of the lock: a restored kernel
 * then has no hart halfway through anything, and starts them all afresh. */
static bool parking;
static uint32_t parking_keeper = SMP_MAX_HARTS;
static uint64_t parked_harts; /* by index */

/* At the top of the scheduling loop, where this hart runs no thread: stops
 * here when asked, letting go of the lock first. Never returns then. */
static void park_if_asked(struct hartstate *h, bool took) {
    uint32_t i = smp_hart_index();
    if (!__atomic_load_n(&parking, __ATOMIC_ACQUIRE) || i == parking_keeper || !took) {
        return;
    }
    unload_before_idling(h);
    h->idle = false;
    __atomic_or_fetch(&parked_harts, 1ull << i, __ATOMIC_ACQ_REL);
    klock_exit(true);
    for (;;) {
        (void)sbi_hart_stop();
    }
}

void sched_park_other_harts(void) {
    parking_keeper = smp_hart_index();
    __atomic_store_n(&parking, true, __ATOMIC_RELEASE);
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        if (i != parking_keeper && harts[i].joined) {
            harts[i].preempt_pending = true;
            poke_one_hart(i);
        }
    }
}

uint32_t sched_harts_not_parked(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        bool parked = (__atomic_load_n(&parked_harts, __ATOMIC_ACQUIRE) >> i & 1u) != 0u;
        n += i != parking_keeper && harts[i].joined && !parked ? 1u : 0u;
    }
    return n;
}

uint64_t sched_stop_parking(void) {
    __atomic_store_n(&parking, false, __ATOMIC_RELEASE);
    return __atomic_load_n(&parked_harts, __ATOMIC_ACQUIRE);
}

void sched_hart_unparked(void) {
    __atomic_and_fetch(&parked_harts, ~(1ull << smp_hart_index()), __ATOMIC_ACQ_REL);
}

/* How many times an idle hart's wait ended with nothing to do and it went back to waiting without
 * the kernel lock (plan K4.2, stage 2c). */
static uint64_t idle_stays;

static uint32_t idle_report(char *out, uint32_t room) {
    uint64_t times = 0, cycles = 0;
    klock_idle_retakes(&times, &cycles);
    return (uint32_t)kfmt_snprintf(out, room, "pokes_answered_without_the_kernel_lock: %llu\nidle_stays: %llu\n"
                                              "idle_lock_retakes: %llu\nidle_lock_retake_cycles: %llu\n",
                                   (unsigned long long)trap_pokes_without_the_lock(),
                                   (unsigned long long)__atomic_load_n(&idle_stays, __ATOMIC_RELAXED),
                                   (unsigned long long)times, (unsigned long long)cycles);
}

/* Whether an idle hart that an interrupt woke has nothing to take the kernel lock for: no thread
 * waits to run, its timer is still armed (a tick clears `armed_at`, and arming asks the beat's
 * hooks, which are the kernel lock's), and nobody asked the harts to park or stop. Asked under the
 * scheduler's lock alone. */
static bool nothing_to_do(const struct hartstate *h) {
    SCHED_ENTRY;
    bool armed = h->armed_at != 0 || h->untimed;
    return waiting_count() == 0 && armed && !process_over && !__atomic_load_n(&parking, __ATOMIC_ACQUIRE);
}

/* **An idle hart leaves the kernel lock alone until it has something to do** (plan K4.2, stage 2c).
 * Its wait ended by an interrupt that brought it no work (a poke for a thread another hart took,
 * a device's interrupt) goes back to waiting; every `IDLE_STAYS_MOST`th time it takes the lock all
 * the same, so that whatever this look does not know of (pages to zero ahead) is not left for long. */
#define IDLE_STAYS_MOST 16u

static void idle_until_there_is_work(struct hartstate *h) {
    bool held = klock_held();
    uint32_t stayed = 0;
    if (!held) {
        klock_idle_wait();
        return;
    }
    klock_exit(true);
    trap_wait_for_interrupt();
    while (stayed < IDLE_STAYS_MOST && nothing_to_do(h)) {
        stayed++;
        __atomic_fetch_add(&idle_stays, 1u, __ATOMIC_RELAXED);
        trap_wait_for_interrupt();
    }
    klock_retake_after_idle();
}

/* A thread whose record does not add up is left alone rather than run: its slot is not released
 * either, because something still believes it owns that memory and handing it out again would
 * spread the damage. */
static void set_blocked_as_unsound(uint32_t t) {
    SCHED_ENTRY;
    set_state(t, THREAD_BLOCKED);
}

/* ── the scheduling loop without the kernel lock (plan K4.2, stage 2d) ─────────────────────────
 *
 * A hart between two threads holds no kernel lock. What it does there is the
 * scheduler's own and done under the scheduler's lock (`run_one`: the claim, the hart's `current`,
 * the switch, and the accounting of the thread that came back, all in one hold that is handed
 * across the switch both ways). What is not the scheduler's (a thread to give up, a thread that
 * ended, the timer's arming and the zeroing ahead of an idle hart) takes the kernel lock for itself,
 * and **never with a process's table still loaded** (`loop_takes_the_lock`): whoever frees a table
 * waits for the harts that have it (`waited_for_it_to_unload`), holding that lock. */
enum ran { RAN_NOTHING, RAN_A_THREAD, RAN_ONE_THAT_ENDED, MUST_BE_LOOKED_AT };

static void loop_takes_the_lock(struct hartstate *h) {
    unload_before_idling(h);
    (void)klock_enter();
    loop_lock_takes++;
}

/* Whether resuming `t` is not the plain case: it was told to end and holds nothing, its address
 * space is gone, or its record does not add up. Those are dealt with under the kernel lock. */
static bool must_be_looked_at(uint32_t t) {
    bool ended = threads[t].told_to_end && threads[t].holds == 0;
    bool spaceless = !space_is_alive(threads[t].proc) && !is_the_exiting_thread(t);
    return ended || spaceless || !resume_is_sane(t);
}

/* One turn of the loop under the scheduler's lock: a thread claimed, switched into, and accounted
 * for when the hart is back on its own stack. Runs to 28 lines: the claim, the switch and the
 * accounting must be one hold of the lock, handed across the switch, and a split would re-establish
 * that hold in each half (Rule 11, Locking). */
static enum ran run_one(struct hartstate *h, uint32_t *which) {
    SCHED_ENTRY;
    uint32_t t = claim_held();
    *which = t;
    if (t == SCHED_NO_THREAD) {
        return RAN_NOTHING;
    }
    h->current = t; /* on this hart from here on, for whoever asks */
    if (must_be_looked_at(t)) {
        return MUST_BE_LOOKED_AT;
    }
    threads[t].last_hart = smp_hart_index();
    h->slice_started = timer_ns_recent();
    load_the_space_of(h, &threads[t]);
    fp_restore(threads[t].fp);
    h->resumed_ra = *(const uint64_t *)(uintptr_t)threads[t].ksp; /* SW_RA, switch.S */
    switch_keeping_the_mark(&h->idle_ksp, threads[t].ksp);
    charge_vruntime(t, h->slice_started);
    check_kernel_stack(t);
    h->current = SCHED_NO_THREAD;
    h->preempt_pending = false;
    return states[t] == THREAD_DYING ? RAN_ONE_THAT_ENDED : RAN_A_THREAD;
}

/* The slot of a thread that ended, given back: the scheduler's part. */
static void free_the_ended(uint32_t t) {
    SCHED_ENTRY;
    set_state(t, THREAD_FREE);
    lose_its_files(&threads[t]);
    kobject_unregister(&threads[t].object);
}

/* A thread that ended has left its stack: its slot goes, and who waits for that is told. */
static void finish_the_ended(struct hartstate *h, uint32_t t) {
    loop_takes_the_lock(h);
    free_the_ended(t);
    sibling_wakes += sched_wake_on(&sibling_channel, SCHED_MAX_THREADS);
    wake_the_reaper(threads[t].proc);
    klock_exit(true);
}

/* The hart runs nothing, and a claimed thread that turned out to be resumable after all goes back
 * among the runnable. */
static void off_this_hart(struct hartstate *h, uint32_t t, bool runnable_again) {
    SCHED_ENTRY;
    if (runnable_again) {
        place_on_runqueue(t);
    }
    h->current = SCHED_NO_THREAD;
}

/* A claimed thread that is not simply resumed, under the kernel lock: as the loop with the lock
 * does it (told to end: given up; its space gone: refused; a record that does not add up: left). */
static void look_at_it(struct hartstate *h, uint32_t t) {
    bool again = false;
    loop_takes_the_lock(h);
    if (threads[t].told_to_end && threads[t].holds == 0) {
        struct uproc *of = threads[t].proc;
        abandon(&threads[t]);
        told_to_leave++;
        wake_the_reaper(of);
    } else if (!space_is_alive(threads[t].proc) && !is_the_exiting_thread(t)) {
        refuse_dead_space(t);
    } else if (!resume_is_sane(t)) {
        set_blocked_as_unsound(t);
    } else {
        again = true; /* what was wrong a moment ago no longer is */
    }
    off_this_hart(h, t, again);
    klock_exit(true);
}

/* Idle, said under the scheduler's lock, unless a thread came to wait since the look that found
 * none: its waker read `idle` as false and poked nobody. */
static bool a_thread_waits_for(uint32_t hart) {
    if ((isolated & (1ull << hart)) != 0) {
        return false;
    }
    for (uint32_t i = next_of(runnable_bits, 0); i < SCHED_MAX_THREADS; i = next_of(runnable_bits, i + 1u)) {
        if (candidate(i, hart)) {
            return true;
        }
    }
    return false;
}

/* **Asked of what this hart may run, not of how many threads wait**: a thread that waits for
 * another hart (pinned there) kept every other hart out of its wait, turning in the loop with
 * interrupts off, and the board answered nothing (the first trial of this loop). */
static bool goes_idle(struct hartstate *h) {
    SCHED_ENTRY;
    if (a_thread_waits_for(smp_hart_index())) {
        return false;
    }
    h->idle = true;
    return true;
}

static void no_longer_idle(struct hartstate *h) {
    SCHED_ENTRY;
    h->idle = false;
    if (!poke_everyone && waiting_count() > 1u) {
        pokes_passed_on++;
        poke_idle_harts(); /* more wait than this hart can take: the next idle hart is told */
    }
}

/* **A hart that wakes from its idleness asks for no kernel lock** (the Firefox investigation, 2027-01-01). It
 * used to take the lock back only to say it was idle no longer and give it up: behind whatever held it, with
 * the thread it was woken for waiting meanwhile (1.45 million such takes and 14 s of spinning in five minutes
 * of a browser's starts). Saying so is the scheduler's own, under its own lock, and the loop the hart returns
 * to holds no kernel lock anyway. `minikern.idleretake` is the control. */
static bool idle_leaves_without_the_lock = true;

void sched_idle_retakes_the_lock(bool on) {
    idle_leaves_without_the_lock = !on;
}

/* The wait itself, holding nothing: until an interrupt brings work, or every `IDLE_STAYS_MOST`th time anyway. */
static void wait_while_there_is_nothing(struct hartstate *h) {
    uint32_t stayed = 0;
    trap_wait_for_interrupt();
    while (stayed < IDLE_STAYS_MOST && nothing_to_do(h)) {
        stayed++;
        __atomic_fetch_add(&idle_stays, 1u, __ATOMIC_RELAXED);
        trap_wait_for_interrupt();
    }
}

/* Nothing to run: the timer armed, pages zeroed ahead if any are wanted, then the wait. The kernel
 * lock is taken for the arming and the zeroing and let go for the wait, as before. */
static void idle_once(struct hartstate *h) {
    uint64_t entered;
    loop_takes_the_lock(h);
    klock_tag(0x40000000u);
    sched_arm_timer();
    if (uspace_zero_ahead() || !goes_idle(h)) {
        klock_exit(true);
        return;
    }
    entered = timer_ns();
    if (idle_leaves_without_the_lock) {
        klock_exit(true);
        wait_while_there_is_nothing(h);
        h->idle_ns += timer_ns() - entered;
        no_longer_idle(h); /* the scheduler's own lock; the loop this returns to holds no kernel lock */
        return;
    }
    idle_until_there_is_work(h);
    h->idle_ns += timer_ns() - entered;
    no_longer_idle(h);
    klock_exit(true);
}

/* The loop of a hart that holds no kernel lock between threads. Entered and left with it held. */
static void run_without_the_kernel_lock(struct hartstate *h) {
    h->loop_free = true;
    klock_exit(true);
    while (!process_over) {
        uint32_t t = SCHED_NO_THREAD;
        enum ran what;
        if (__atomic_load_n(&parking, __ATOMIC_ACQUIRE)) {
            loop_takes_the_lock(h);
            park_if_asked(h, true);
            klock_exit(true);
        }
        what = run_one(h, &t);
        if (what == RAN_NOTHING) {
            idle_once(h);
        } else if (what == RAN_ONE_THAT_ENDED) {
            finish_the_ended(h, t);
        } else if (what == MUST_BE_LOOKED_AT) {
            look_at_it(h, t);
        }
    }
    (void)klock_enter();
    h->loop_free = false;
}

void sched_run(void) {
    struct hartstate *h;
    bool took = klock_enter();
    h = me();
    h->joined = true;
    h->joined_ns = timer_ns();
    /* Dynamic ticks, on by default; `minikern.periodic` puts the 100 Hz
     * clock back. docs/PREEMPTION_MODEL.md says what is built. */
    if (dynticks_wanted) {
        timer_take_over();
    }
    run_without_the_kernel_lock(h);
    h->joined = false;
    klock_exit(took);
}

void sched_yield_now(void) {
    SCHED_ENTRY;
    yield_held();
}

static void yield_held(void) {
    struct thread *t = running_thread();
    if (t == NULL) {
        return;
    }
    /* **Only a thread that is still allowed to run becomes runnable
     * again.** This set `THREAD_RUNNABLE` unconditionally, and the
     * preemption path is exactly where a thread that has been ended or
     * stopped finds out about it — so the assignment undid the thing being
     * asked of it. A `THREAD_DYING` thread came back as runnable and was
     * re-claimed, which is why a thread told to leave its hart appeared to
     * leave for a moment and then carry on; and a `THREAD_STOPPED` one
     * resumed in spite of its `SIGSTOP`, which had never been seen because
     * no test had stopped a thread that was running on another hart.
     *
     * Measured before the fix: the kernel waited 6,179 µs for a thread to
     * leave a hart it was never going to leave, and only got its answer
     * from the window between a yield and the next claim. */
    if (states[slot_of(t)] == THREAD_RUNNING) {
        set_state(slot_of(t), THREAD_RUNNABLE);
    }
    yield_to_scheduler();
}

/* The address space a thread's user addresses belong to: its page-table
 * root, which a vfork child shares with its parent. */
static uint64_t space_of(const struct thread *t) {
    return t != NULL && t->proc != NULL ? (uint64_t)t->proc->pt.root_phys : 0u;
}

#define FUTEX_ANY_BITS 0xffffffffu

/* Whether t is asleep on the futex at addr of that address space. */
static bool waits_on_futex(const struct thread *t, uint64_t space, virt_t addr) {
    return states[slot_of(t)] == THREAD_BLOCKED && t->wait_chan == NULL && t->futex_addr == addr &&
           t->futex_space == space;
}

static bool futex_wait_in(uint64_t space, virt_t addr, uint64_t deadline_ns, uint32_t bits);
static uint32_t futex_wake_in(uint64_t space, virt_t addr, uint32_t count, uint32_t bits);

/* **Who may be asleep on a user futex, readable without the kernel lock**
 * (plan K8.3). A count a bucket of (address space, address): a thread is in
 * it from before it reads the futex word until its wait is over. A waker
 * changed the word before it called, so one that reads 0 here has nobody to
 * wake: whoever comes later counts itself first and then reads the changed
 * word. Both sides put a full fence between their store and their load; that
 * order is the whole argument. Buckets are shared by hash, so a count above
 * 0 says only "ask under the lock". */
#define FUTEX_INTEREST_BUCKETS 4096u
static uint32_t futex_interest[FUTEX_INTEREST_BUCKETS];

static uint32_t interest_bucket(uint64_t space, virt_t addr) {
    return (uint32_t)(((space ^ (uint64_t)addr) * 0x9e3779b97f4a7c15ull) >> 40) & (FUTEX_INTEREST_BUCKETS - 1u);
}

static void end_interest(struct thread *t) {
    if (t->futex_interest != 0) {
        (void)__atomic_sub_fetch(&futex_interest[t->futex_interest - 1u], 1u, __ATOMIC_SEQ_CST);
        t->futex_interest = 0;
    }
}

static void begin_interest(struct thread *t, uint64_t space, virt_t addr) {
    uint32_t b = interest_bucket(space, addr);
    end_interest(t);
    (void)__atomic_add_fetch(&futex_interest[b], 1u, __ATOMIC_SEQ_CST);
    t->futex_interest = b + 1u;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

/* **A futex wait is a wait in three steps too** (plan K4.2, stage 2e): the thread says what it is
 * about to look at before it reads the futex word, a wake that comes between that look and the sleep
 * marks it (`mark_the_expecting`), and the sleep then does not happen. That is what lets a wake be
 * made under the scheduler's lock alone: the waiter's look and sleep are no longer one hold of a lock
 * the waker also takes. */
static void expect_the_futex(struct thread *t, uint64_t space, virt_t addr) {
    begin_interest(t, space, addr);
    t->futex_addr = addr, t->futex_space = space, t->futex_bits = FUTEX_ANY_BITS;
    t->wait_chan = NULL, t->woken = false;
    t->expecting = true, t->futex_expected = true;
    slotbits_put(expecting_bits, slot_of(t));
}

void sched_futex_expect_user(virt_t addr) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t != NULL) {
        expect_the_futex(t, space_of(t), addr);
    }
}

/* The same for a futex with a key of its own (a shared one in an area): **what is expected is the
 * key the wait will sleep on and the wake will look for**, never the caller's address of it. Said
 * with the address, the sleep found that what it had said no longer stood and did not happen: every
 * wait on a shared futex came back at once as woken (2026-12-28, a day's kernels; a program's
 * window was never made, because its wait of a second for the display server took no time). */
void sched_futex_expect_keyed(uint64_t space, virt_t key) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t != NULL) {
        expect_the_futex(t, space, key);
    }
}

void sched_futex_expect_no_more(void) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t == NULL) {
        return;
    }
    end_interest(t);
    if (t->futex_expected) {
        t->expecting = false, t->futex_expected = false;
        slotbits_drop(expecting_bits, slot_of(t));
    }
}

/* At a futex wait's sleep: whether it must not happen. A wake marked the thread since it said what
 * it would look at, or the thread waited for something else meanwhile and what it said no longer
 * stands (a wake may have gone by unseen: it looks again, as after any wake). */
static uint64_t futex_sleeps_not_made, futex_waiters_marked, futex_wakes_without_the_lock;

static bool a_wake_came_first(struct thread *t, uint64_t space, virt_t addr) {
    bool stands = t->expecting && t->wait_chan == NULL && t->futex_addr == addr && t->futex_space == space;
    bool came = !stands || t->woken;
    if (!t->futex_expected) {
        return false; /* a kernel key's wait: its look and its waker are under the kernel lock */
    }
    t->expecting = false;
    slotbits_drop(expecting_bits, slot_of(t));
    futex_sleeps_not_made += came ? 1u : 0u;
    return came;
}

/* A wake as it meets the threads that are about to sleep on the futex: marked, and counted as
 * woken (each will answer its caller as a woken waiter does). */
static uint32_t mark_the_expecting(uint64_t space, virt_t addr, uint32_t count) {
    uint32_t marked = 0;
    for (uint32_t i = next_of(expecting_bits, 0); i < SCHED_MAX_THREADS && marked < count;
         i = next_of(expecting_bits, i + 1u)) {
        struct thread *t = &threads[i];
        if (t->futex_expected && t->expecting && !t->woken && t->wait_chan == NULL && t->futex_addr == addr &&
            t->futex_space == space) {
            t->woken = true;
            marked++;
        }
    }
    futex_waiters_marked += marked;
    return marked;
}

bool sched_futex_nobody_waits_user(virt_t addr) {
    const struct thread *t = running_thread();
    if (t == NULL) {
        return false;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return __atomic_load_n(&futex_interest[interest_bucket(space_of(t), addr)], __ATOMIC_SEQ_CST) == 0;
}

bool sched_futex_wait(virt_t addr, uint64_t deadline_ns) {
    return futex_wait_in(0, addr, deadline_ns, FUTEX_ANY_BITS);
}

bool sched_futex_wait_user(virt_t addr, uint64_t deadline_ns, uint32_t bits) {
    return futex_wait_in(space_of(running_thread()), addr, deadline_ns, bits);
}

uint32_t sched_futex_wake(virt_t addr, uint32_t count) {
    return futex_wake_in(0, addr, count, FUTEX_ANY_BITS);
}

uint32_t sched_futex_wake_user(virt_t addr, uint32_t count, uint32_t bits) {
    return futex_wake_in(space_of(running_thread()), addr, count, bits);
}

bool sched_futex_wait_keyed(uint64_t space, virt_t key, uint64_t deadline_ns, uint32_t bits) {
    return futex_wait_in(space, key, deadline_ns, bits);
}

uint32_t sched_futex_wake_keyed(uint64_t space, virt_t key, uint32_t count, uint32_t bits) {
    return futex_wake_in(space, key, count, bits);
}

/* **A private futex wake made with the scheduler's lock alone** (plan K4.2 stage 2e; the default,
 * `minikern.wakeheld` turns it off), from the trap handler's short way, before the kernel lock is taken. False: not this way. */
static bool wake_free;

void sched_wake_without_the_kernel_lock(bool on) {
    wake_free = on;
}

bool sched_futex_wake_user_free(virt_t addr, uint32_t count, uint32_t bits, uint32_t *woke) {
    const struct thread *t = running_thread();
    if (!wake_free || t == NULL || t->proc == NULL) {
        return false;
    }
    *woke = futex_wake_in(space_of(t), addr, count, bits);
    futex_wakes_without_the_lock++;
    return true;
}

uint32_t sched_futex_move_user(virt_t from, virt_t to, uint32_t count) {
    SCHED_ENTRY;
    uint64_t space = space_of(running_thread());
    uint32_t moved = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS && moved < count; i++) {
        if (sleeps_for[i] == (uint64_t)from && waits_on_futex(&threads[i], space, from)) {
            threads[i].futex_addr = to;
            sleeps_for[i] = (uint64_t)to;
            count_the_sleeper(i, THREAD_BLOCKED); /* counted where it sleeps now */
            begin_interest(&threads[i], space, to); /* counted where it waits now */
            moved++;
        }
    }
    return moved;
}

void sched_set_clear_tid(uint64_t tid, virt_t addr) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] != THREAD_FREE && threads[i].tid == tid) {
            threads[i].clear_tid = addr;
            return;
        }
    }
}

virt_t sched_take_clear_tid(void) {
    struct thread *t = running_thread();
    virt_t addr = t != NULL ? t->clear_tid : 0;
    if (t != NULL) {
        t->clear_tid = 0;
    }
    return addr;
}

/* **A thread another thread's exit has ended does not block: it leaves.**
 *
 * `sched_end_siblings` marks a sibling that is on a hart `THREAD_DYING` and
 * pokes it, expecting it to leave on its way back to user space. But the
 * poke can lose the race to the sibling's own trap: a Go thread enters
 * `nanosleep` or a futex wait, and every blocking path set `THREAD_BLOCKED`
 * unconditionally, **erasing the dying**. Off its hart, it no longer held
 * up the exit, which then freed the address space; later the sleep ended,
 * and the scheduler resumed a thread of a dead process into freed page
 * tables, holding the kernel lock: the boot hang `KLOCK STUCK` with a
 * resume tag and nothing after it, or a fault walk that never ended
 * ("resumed into sched_sleep_until", 2026-12-16, docs/STABILITY.md K1).
 *
 * Leaving here is the same exit the poke would have caused: switched away
 * as `THREAD_DYING`, the hart's loop releases the slot (`let_go_of`) and
 * never resumes it, so this does not return. The exiting thread itself is
 * `THREAD_DYING` too and must still block (it waits for its siblings that
 * way), which is why the mark is `told_to_end` and not the state. */
static bool leave_if_told_to_end(struct thread *t) {
    if (!t->told_to_end || t->holds != 0) {
        return false; /* not ended, or ended but finishing what it holds */
    }
    set_state(slot_of(t), THREAD_DYING);
    told_to_leave++;
    yield_to_scheduler();
    return true;
}

void sched_hold(int32_t delta) {
    struct thread *t = running_thread();
    if (t == NULL) {
        return; /* the boot path: no thread, nothing to end */
    }
    if (delta > 0) {
        t->holds += (uint32_t)delta;
    } else if (t->holds >= (uint32_t)-delta) {
        t->holds -= (uint32_t)-delta;
    } else {
        unbalanced_holds++;
        t->holds = 0;
    }
}

bool sched_use_file(struct file *f) {
    struct thread *t = running_thread();
    for (uint32_t i = 0; t != NULL && i < FD_USE_MAX; i++) {
        if (t->uses[i] == f) {
            return false;
        }
        if (t->uses[i] == NULL) {
            t->uses[i] = f;
            return true;
        }
    }
    return false;
}

uint32_t sched_take_used_files(struct file **out) {
    struct thread *t = running_thread();
    uint32_t n = 0;
    for (; t != NULL && n < FD_USE_MAX && t->uses[n] != NULL; n++) {
        out[n] = t->uses[n];
        t->uses[n] = NULL;
    }
    return n;
}

uint32_t sched_unbalanced_holds(void) {
    return unbalanced_holds;
}

bool sched_current_is_ended(void) {
    const struct thread *t = running_thread();
    return t == NULL || t->told_to_end;
}

void sched_leave_if_ended(void) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t != NULL) {
        (void)leave_if_told_to_end(t);
    }
}

static bool futex_sleep_held(struct thread *t, uint64_t space, virt_t addr, uint64_t deadline_ns, uint32_t bits);

static bool futex_wait_in(uint64_t space, virt_t addr, uint64_t deadline_ns, uint32_t bits) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t == NULL || leave_if_told_to_end(t)) {
        return false;
    }
    return futex_sleep_held(t, space, addr, deadline_ns, bits);
}

/* **A futex wait that takes no kernel lock, asleep or awake** (plan K4.2, stage 3, step 1;
 * the default since 2026-12-29; `minikern.waitheld` turns it off). The caller is the trap handler's short way: it has said
 * what it expects (`sched_futex_expect_user`) and read the word. The thread sleeps under the
 * scheduler's lock alone and, resumed, does not take the kernel lock (`stays_free`); this hart's
 * timer is armed for it here, under the scheduler's lock, as `back_under_the_kernel_lock` does for
 * the others.
 *
 * **What the way back would have looked at is looked at here, under the scheduler's lock**: whether
 * the thread was told to end, to freeze or to give the hart up, and whether a signal waits for it. A
 * signal is raised under this lock (`sched_raise_on_thread`), so one raised before this look is
 * seen by it, and one raised after it meets a thread that is as good as in its program already, as
 * for any running thread. Anything found, or a sleep that no wake ended, and the call is finished
 * under the kernel lock, the long way's way. */
static bool wait_free;
static uint64_t futex_waits_without_the_lock, futex_waits_finished_under_it;

void sched_wait_without_the_kernel_lock(bool on) {
    wait_free = on;
}

static bool nothing_is_wanted_of(const struct thread *t) {
    return !me()->preempt_pending && !t->told_to_end && t->freeze == 0 &&
           signal_nothing_waits_for(&t->signals, t->proc);
}

static bool tick_free;

void sched_tick_without_the_kernel_lock(bool on) {
    tick_free = on;
}

/* **A pre-emption without the kernel lock** (plan K4.2 stage 3, 2027-01-01; `minikern.freepreempt`, off while it
 * is new). A thread taken off its hart in its program (its slice ended, or a more important thread woke) took the
 * kernel lock twice for it: once to go its way back, where it gave the hart up, and once when it was resumed, to
 * finish a way back that had nothing left in it. Under a film in a browser that was a third of all the lock's
 * takes. When its hart is the only thing wanted of the thread it gives the hart up here, under the scheduler's
 * lock alone, and resumed it does not take the kernel lock (`stays_free`, as a futex wait made without it); what
 * is wanted of it is looked at again then, since a signal or an order to end may have come while it waited. */
static bool preempt_involuntarily = true; /* `minikern.cooperative` turns it off: the tick takes no hart from a running thread */
static bool preempt_free;
static uint64_t preempts_without_the_lock;

void sched_preempt_without_the_kernel_lock(bool on) {
    preempt_free = on;
}

uint64_t sched_preempts_without_the_kernel_lock(void) {
    return __atomic_load_n(&preempts_without_the_lock, __ATOMIC_RELAXED);
}

static bool only_its_hart_is_wanted(const struct thread *t) {
    return preempt_free && preempt_involuntarily && me()->preempt_pending && !t->told_to_end && t->freeze == 0 &&
           t->holds == 0 && signal_nothing_waits_for(&t->signals, t->proc);
}

/* The hart given up inside the caller's entry; back (on any hart), that hart's timer is armed for the thread. */
static void give_the_hart_up_free(struct thread *t) {
    me()->preempt_pending = false;
    t->stays_free = true;
    yield_held();
    t->stays_free = false;
    sched_arm_timer();
    armed_by[smp_hart_index() < SMP_MAX_HARTS ? smp_hart_index() : 0u] = cycles_now();
    __atomic_fetch_add(&preempts_without_the_lock, 1u, __ATOMIC_RELAXED);
}

/* After the tick's own part (or a poke's): the timer armed for what holds now, the hart given up when that
 * is all that is wanted, and whether anything is wanted of the thread, all under the scheduler's lock. */
static enum sched_free_tick after_a_free_tick(void) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t == NULL || t->proc == NULL) {
        return SCHED_FREE_TICK_FINISH;
    }
    sched_arm_timer();
    if (only_its_hart_is_wanted(t)) {
        give_the_hart_up_free(t);
    }
    return nothing_is_wanted_of(t) ? SCHED_FREE_TICK_DONE : SCHED_FREE_TICK_FINISH;
}

enum sched_free_tick sched_poke_free(bool really) {
    if (!preempt_free || !tick_free || !wait_free) {
        return SCHED_FREE_TICK_NOT;
    }
    return really ? after_a_free_tick() : SCHED_FREE_TICK_DONE;
}

enum sched_free_tick sched_tick_free(void) {
    enum sched_free_tick how;
    if (!tick_free || !wait_free || !timer_tick_quietly()) {
        return SCHED_FREE_TICK_NOT;
    }
    how = after_a_free_tick();
    if (how == SCHED_FREE_TICK_DONE) {
        __atomic_fetch_add(&ticks_without_the_lock, 1u, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_add(&ticks_finished_under_it, 1u, __ATOMIC_RELAXED);
    }
    return how;
}

enum sched_free_wait sched_futex_wait_user_free(virt_t addr, uint32_t bits, uint64_t deadline_ns) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    bool woken;
    if (!wait_free || t == NULL || t->proc == NULL || t->told_to_end || t->freeze != 0 || t->holds != 0) {
        return SCHED_FREE_WAIT_NOT;
    }
    t->stays_free = true;
    woken = futex_sleep_held(t, space_of(t), addr, deadline_ns, bits);
    t->stays_free = false;
    sched_arm_timer();
    armed_by[smp_hart_index() < SMP_MAX_HARTS ? smp_hart_index() : 0u] = cycles_now();
    futex_waits_without_the_lock++;
    if (nothing_is_wanted_of(t) && (woken || (deadline_ns != 0 && timer_ns() >= deadline_ns))) {
        return woken ? SCHED_FREE_WAIT_WOKEN : SCHED_FREE_WAIT_TIMED_OUT;
    }
    futex_waits_finished_under_it++;
    return woken ? SCHED_FREE_WAIT_WOKEN_AND_WANTED : SCHED_FREE_WAIT_NOT_WOKEN;
}

/* The sleep itself, inside the caller's entry. */
static bool futex_sleep_held(struct thread *t, uint64_t space, virt_t addr, uint64_t deadline_ns, uint32_t bits) {
    if (a_wake_came_first(t, space, addr)) {
        return true;
    }
    t->futex_addr = addr;
    t->futex_space = space;
    t->futex_bits = bits;
    sleeps_for[slot_of(t)] = (uint64_t)addr;
    t->wait_chan = NULL;
    t->futex_deadline = deadline_ns;
    note_deadline(t, deadline_ns);
    t->woken = false;
    set_state(slot_of(t), THREAD_BLOCKED);
    trace("waits on", me()->current, addr);
    if (deadline_ns != 0) {
        timer_wake_at(deadline_ns);
    }
    /* **Always** give the hart up, even when nothing else is runnable.
     *
     * An earlier version spun on the clock here in that case, to avoid
     * sleeping on a one-hart machine with nothing to wake it — and it did
     * that **holding the kernel lock**, which shut every other hart out of
     * the kernel for the whole timeout. The symptom was a `time.Sleep(50ms)`
     * taking 940 ms on four harts and 55 ms on one: the sleeping hart was
     * not slow, it was holding the thing every other hart needed.
     *
     * Giving the hart up instead lets its scheduling loop idle properly,
     * which releases the lock across the wait. A machine with nothing
     * runnable and nothing with a deadline is a deadlock in the program, and
     * `report_deadlock_once` says so rather than hanging silently. */
    yield_to_scheduler();
    /* Back here only because something made this thread runnable again:
     * a wake, or the tick noticing the deadline. */
    came_back_at[smp_hart_index() < SMP_MAX_HARTS ? smp_hart_index() : 0u] = cycles_now();
    t->futex_addr = 0;
    return t->woken;
}

/* Sleeps until a deadline, with nothing to be woken by.
 *
 * It is a blocked thread with a deadline and **no address**, so no `futex`
 * wake can match it: `futex_addr` is 0 and a wake on address 0 is refused
 * before it reaches the scheduler. The tick is what ends it.
 *
 * It exists because the alternative is a spin. `nanosleep` and an idle
 * runtime's `epoll_pwait` both used to loop on the clock calling
 * `sched_yield_now`, which on four harts produced **four and a half million
 * thread switches** for a program that ran for 56 milliseconds — correct,
 * and almost all of it the scheduler talking to itself. A sleeping thread
 * costs one switch. */
/* A sleep's lateness in two parts: the tick finding the deadline passed
 * (the timer's part), and the woken thread getting a hart (the run queue's). */
static struct {
    uint64_t count, timer_ns_sum, timer_ns_max, run_ns_sum, run_ns_max;
} lateness;

static void split_the_lateness(const struct thread *t, uint64_t deadline_ns) {
    uint64_t woke = t->deadline_woke_ns, now = timer_ns();
    if (woke == 0u || woke < deadline_ns || now < woke) {
        return; /* not woken by the tick */
    }
    lateness.count++;
    lateness.timer_ns_sum += woke - deadline_ns;
    lateness.timer_ns_max = woke - deadline_ns > lateness.timer_ns_max ? woke - deadline_ns : lateness.timer_ns_max;
    lateness.run_ns_sum += now - woke;
    lateness.run_ns_max = now - woke > lateness.run_ns_max ? now - woke : lateness.run_ns_max;
}

void sched_sleep_lateness(uint64_t out[5]) {
    out[0] = lateness.count;
    out[1] = lateness.timer_ns_sum;
    out[2] = lateness.timer_ns_max;
    out[3] = lateness.run_ns_sum;
    out[4] = lateness.run_ns_max;
}

bool sched_sleep_until(uint64_t deadline_ns) {
    klock_note_waiter((uint64_t)(uintptr_t)__builtin_return_address(0));
    SCHED_ENTRY;
    struct thread *t = running_thread();
    uint64_t late;
    if (t == NULL || deadline_ns == 0 || leave_if_told_to_end(t)) {
        return false;
    }
    t->futex_addr = 0;
    t->wait_chan = NULL;
    t->futex_deadline = deadline_ns;
    note_deadline(t, deadline_ns);
    t->woken = false;
    t->deadline_woke_ns = 0;
    sleeps_for[slot_of(t)] = 0; /* nothing: only its deadline wakes it */
    set_state(slot_of(t), THREAD_BLOCKED);
    /* Ask for an interrupt at the deadline rather than waiting for the next
     * tick. Without this a 20-microsecond sleep costs up to 10 milliseconds,
     * and a runtime that makes a hundred of them in a row pays for every
     * one. */
    timer_wake_at(deadline_ns);
    yield_to_scheduler();
    /* How late the wake-up was, which is the kernel's own contribution to a
     * sleep and the only way to tell it apart from a runtime that chose not
     * to sleep. The tick is 10 ms, so a few milliseconds late is the floor;
     * anything much larger is this kernel's fault and not the program's. */
    late = timer_ns() > deadline_ns ? timer_ns() - deadline_ns : 0u;
    split_the_lateness(t, deadline_ns);
    sleeps++;
    late_total += late;
    worst_late = late > worst_late ? late : worst_late;
    return true;
}

void sched_sleep_report(uint64_t *count, uint64_t *average_late_us, uint64_t *worst_late_us) {
    *count = sleeps;
    *average_late_us = sleeps == 0 ? 0u : late_total / sleeps / 1000u;
    *worst_late_us = worst_late / 1000u;
}

static uint32_t futex_wake_in(uint64_t space, virt_t addr, uint32_t count, uint32_t bits) {
    SCHED_ENTRY;
    uint32_t woke = 0;
    bool poked = false;
    /* Logged even when it matches nothing. A wake with no waiter is the
     * normal case for a futex — the other side had not got there yet — but
     * it is also exactly what a *lost* wakeup looks like, and the two can
     * only be told apart by seeing both sides. */
    trace("wakes", me()->current, addr);
    if (addr == 0) {
        return 0; /* no futex lives at address 0; a sleeper's slot does */
    }
    woke = space != 0 ? mark_the_expecting(space, addr, count) : 0u;
    if (!somebody_sleeps_for((uint64_t)addr)) {
        return woke;
    }
    for (uint32_t i = next_of(blocked_bits, 0); i < SCHED_MAX_THREADS && woke < count; i = next_of(blocked_bits, i + 1u)) {
        if (sleeps_for[i] != (uint64_t)addr) {
            continue;
        }
        if (waits_on_futex(&threads[i], space, addr) && (threads[i].futex_bits & bits) != 0) {
            place_on_runqueue(i);
            threads[i].woken = true;
            threads[i].futex_addr = 0;
            end_interest(&threads[i]); /* woken is no longer waiting: the next wake here need not look for it */
            woke++;
            poked = true;
            trace("woken on", i, addr);
        }
    }
    if (poked) {
        poke_idle_harts();
    }
    return woke;
}

int sched_wait_on(const void *chan, uint64_t deadline_ns) {
    klock_note_waiter((uint64_t)(uintptr_t)__builtin_return_address(0));
    SCHED_ENTRY;
    return wait_on_held(chan, deadline_ns);
}

/* **A wait in three steps** (plan K4.2, stage 2b; core/waitmark.h, whose test tries every order):
 * `sched_wait_begin(chan)`, the caller's look at its condition, `sched_wait_block(deadline)`. A wake
 * on the channel between the begin and the sleep is kept by the mark and the sleep does not
 * happen. `sched_wait_on` is the two in one call, for callers whose look is made under the kernel
 * lock: for them nothing changes. The thread's three fields are the mark, held as one here. */
static uint64_t waits_met_by_a_wake, begun_marked, begins_overtaken;

static struct waitmark mark_of(const struct thread *t) {
    return (struct waitmark){.chan = t->wait_chan, .expecting = t->expecting, .woken = t->woken};
}

static void keep_mark(struct thread *t, const struct waitmark *m) {
    t->wait_chan = m->chan, t->expecting = m->expecting, t->woken = m->woken;
    if (m->expecting) {
        slotbits_put(expecting_bits, slot_of(t));
    } else {
        slotbits_drop(expecting_bits, slot_of(t));
    }
}

static void begin_held(struct thread *t, const void *chan) {
    struct waitmark m = mark_of(t);
    waitmark_begin(&m, chan);
    keep_mark(t, &m);
}

void sched_wait_begin(const void *chan) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t != NULL && chan != NULL) {
        begin_held(t, chan);
    }
}

void sched_wait_cancel(void) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t != NULL) {
        struct waitmark m = mark_of(t);
        waitmark_cancel(&m);
        keep_mark(t, &m);
    }
}

static int block_held(struct thread *t, uint64_t deadline_ns);

/* The sleep of a begun wait. A thread whose begin is no longer standing (it waited for something
 * else during its look, which began anew) waits as `sched_wait_on` does: its look was under the
 * kernel lock all the same, and it will look again. */
int sched_wait_block(const void *chan, uint64_t deadline_ns) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t == NULL || chan == NULL) {
        return KERR_INVAL;
    }
    if (!t->expecting || t->wait_chan != chan) {
        begins_overtaken++;
        begin_held(t, chan);
    }
    return block_held(t, deadline_ns);
}

static int wait_on_held(const void *chan, uint64_t deadline_ns) {
    struct thread *t = running_thread();
    if (t == NULL || chan == NULL) {
        return KERR_INVAL;
    }
    begin_held(t, chan);
    return block_held(t, deadline_ns);
}

static int block_held(struct thread *t, uint64_t deadline_ns) {
    struct waitmark m = mark_of(t);
    bool sleeps = waitmark_must_block(&m);
    keep_mark(t, &m);
    if (!sleeps) {
        waits_met_by_a_wake++;
        return KERR_OK;
    }
    if (leave_if_told_to_end(t)) {
        t->wait_chan = NULL;
        return KERR_TIMEDOUT;
    }
    t->futex_addr = 0;
    t->futex_deadline = deadline_ns;
    note_deadline(t, deadline_ns);
    sleeps_for[slot_of(t)] = (uint64_t)(uintptr_t)t->wait_chan;
    set_state(slot_of(t), THREAD_BLOCKED);
    if (deadline_ns != 0) {
        timer_wake_at(deadline_ns);
    }
    yield_to_scheduler();
    t->wait_chan = NULL;
    return t->woken ? KERR_OK : KERR_TIMEDOUT;
}

/* A wake as it meets the threads that have begun a wait on the channel and not yet slept: their
 * sleep will not happen. They are not counted as woken: a waker that wakes one wakes a sleeper too. */

static void mark_who_has_begun(const void *chan) {
    for (uint32_t i = next_of(expecting_bits, 0); i < SCHED_MAX_THREADS; i = next_of(expecting_bits, i + 1u)) {
        struct waitmark m = mark_of(&threads[i]);
        (void)waitmark_wake(&m, chan, false);
        begun_marked += m.woken && !threads[i].woken ? 1u : 0u;
        keep_mark(&threads[i], &m);
    }
}

static uint32_t waits_report(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room, "futex_waits_without_the_kernel_lock: %llu\nfutex_waits_finished_under_it: %llu\n"
                                              "futex_wakes_without_the_kernel_lock: %llu\nfutex_waiters_marked_before_sleep: %llu\n"
                                              "futex_sleeps_not_made: %llu\nwakes_asked: %llu\nwakes_with_nobody_asleep: %llu\n"
                                              "waits_begun_then_marked_by_a_wake: %llu\nwaits_that_did_not_sleep: %llu\n"
                                              "waits_whose_begin_was_overtaken: %llu\n",
                                   (unsigned long long)futex_waits_without_the_lock,
                                   (unsigned long long)futex_waits_finished_under_it,
                                   (unsigned long long)futex_wakes_without_the_lock,
                                   (unsigned long long)futex_waiters_marked, (unsigned long long)futex_sleeps_not_made,
                                   (unsigned long long)wakes_asked, (unsigned long long)wakes_with_nobody,
                                   (unsigned long long)begun_marked, (unsigned long long)waits_met_by_a_wake,
                                   (unsigned long long)begins_overtaken);
}

uint32_t sched_wake_on(const void *chan, uint32_t max) {
    SCHED_ENTRY;
    uint32_t woke = 0;
    if (chan == NULL) {
        return 0;
    }
    for (uint32_t i = somebody_sleeps_for((uint64_t)(uintptr_t)chan) ? next_of(blocked_bits, 0) : SCHED_MAX_THREADS;
         i < SCHED_MAX_THREADS && woke < max; i = next_of(blocked_bits, i + 1u)) {
        struct waitmark m;
        if (sleeps_for[i] != (uint64_t)(uintptr_t)chan) {
            continue;
        }
        m = mark_of(&threads[i]);
        if (states[i] == THREAD_BLOCKED && waitmark_wake(&m, chan, true)) {
            place_on_runqueue(i);
            keep_mark(&threads[i], &m);
            woke++;
        }
    }
    mark_who_has_begun(chan);
    if (woke > 0) {
        poke_idle_harts();
    }
    return woke;
}

uint32_t sched_live_threads(void) {
    uint32_t live = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        live += states[i] != THREAD_FREE && states[i] != THREAD_DYING && !is_kernel_thread(i) ? 1u : 0u;
    }
    return live;
}

uint32_t sched_runnable_threads(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        enum thread_state s = states[i];
        n += (s == THREAD_RUNNABLE || s == THREAD_RUNNING) && threads[i].proc != NULL ? 1u : 0u;
    }
    return n;
}

uint32_t sched_threads_of(const struct uproc *p) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        n += states[i] != THREAD_FREE && threads[i].proc == p ? 1u : 0u;
    }
    return n;
}

uint32_t sched_live_threads_of(const struct uproc *p) {
    uint32_t live = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        live += states[i] != THREAD_FREE && states[i] != THREAD_DYING &&
                        threads[i].proc == p
                    ? 1u
                    : 0u;
    }
    return live;
}

uint64_t sched_current_tid(void) {
    struct thread *t = running_thread();
    return t == NULL ? 0 : t->tid;
}

struct uproc *sched_current_proc(void) {
    struct thread *t = running_thread();
    return t == NULL ? NULL : t->proc;
}

struct thread_signals *sched_current_signals(void) {
    struct thread *t = running_thread();
    return t == NULL ? NULL : &t->signals;
}

struct uproc *sched_proc_of(uint64_t tid) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] != THREAD_FREE && states[i] != THREAD_DYING &&
            threads[i].tid == tid) {
            return threads[i].proc;
        }
    }
    return NULL;
}

uint64_t sched_hart_idle_ns(uint32_t hart_index) {
    return hart_index < SMP_MAX_HARTS ? harts[hart_index].idle_ns : 0u;
}

void sched_report_threads(void) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        const struct thread *t = &threads[i];
        if (states[slot_of(t)] == THREAD_FREE) {
            continue;
        }
        kprintf("sched: thread %u tid %llu pid %u state %u woken %u futex %llx deadline %llu "
                "chan %llx last hart %u harts %llx\n", i, (unsigned long long)t->tid,
                t->proc != NULL ? t->proc->pid : 0u, (uint32_t)states[slot_of(t)], t->woken,
                (unsigned long long)t->futex_addr, (unsigned long long)t->futex_deadline,
                (unsigned long long)(uintptr_t)t->wait_chan, t->last_hart,
                (unsigned long long)t->harts);
    }
}

uint64_t sched_hart_online_ns(uint32_t hart_index) {
    const struct hartstate *h = hart_index < SMP_MAX_HARTS ? &harts[hart_index] : NULL;
    return h != NULL && h->joined ? timer_ns() - h->joined_ns : 0u;
}

uint32_t sched_hart_switches(uint32_t hart_index) {
    return hart_index < SMP_MAX_HARTS ? (uint32_t)harts[hart_index].switches : 0u;
}

/* The thread is ending: not free yet (the slot is released by the scheduling loop, once the switch
 * has left this stack). Whether it was the last of its process. */
static bool begins_to_end(struct thread *t) {
    SCHED_ENTRY;
    set_state(slot_of(t), THREAD_DYING);
    return sched_live_threads_of(t->proc) == 0;
}

/* Off its stack for the last time: the switch never comes back, and the `ksp` it writes goes to a
 * slot that is still this thread's, which is the point of `THREAD_DYING`. */
static void leaves_for_good(void) {
    SCHED_ENTRY;
    yield_to_scheduler();
}

/* **The process's exit is not made from inside the scheduler's lock** (plan K4.2): `uspace_exit`
 * closes files, frees memory, sleeps and comes back into the scheduler many times. It was called
 * from inside this entry, with the lock held and interrupts off for all of it; found when a stress
 * of exits showed five entries made from inside this one. */
void sched_exit_thread(int64_t status) {
    struct thread *t = running_thread();
    if (t == NULL) {
        return;
    }
    trace("ends with status", me()->current, (uint64_t)status);
    if (begins_to_end(t)) {
        /* The status goes to whoever waits for the process (its parent, or `uspace_run`), which may
         * be on another hart: recorded, not returned. */
        uspace_exit(status);
    }
    leaves_for_good();
}

void sched_exit_proc(struct uproc *p, bool is_root) {
    klock_note_waiter((uint64_t)(uintptr_t)__builtin_return_address(0));
    SCHED_ENTRY;
    struct thread *t = running_thread();
    /* Only the harts' loops stop, and only for the process they were
     * started for. A child ending must leave its parent running. */
    process_over = process_over || is_root;
    /* **And every idle hart told to look.** The loop's exit condition is
     * only read after a wake, so a hart asleep in `wfi` learns the process
     * is over when something interrupts it — and with nothing else due, that
     * was whatever tick happened to come next, or nothing at all. The hart
     * then stayed in the scheduler, and `uspace_run` waits for every hart to
     * leave before freeing what they stand on: the machine stopped with no
     * output, which is how this was found. It is the same rule this
     * scheduler already follows for work appearing, applied to work running
     * out. */
    if (process_over) {
        poke_idle_harts();
    }
    /* Every thread **of this process**, not every thread: one left RUNNABLE
     * would be claimed by a hart whose loop has not noticed yet, and one
     * belonging to another process must not be touched at all.
     *
     * **And not all of them freed.** This marked every slot `THREAD_FREE`,
     * including one running on another hart — the slot-alias bug that
     * `THREAD_DYING` exists for, in its third location: a free slot is one
     * `find_free_slot` may hand to a new thread while the old one is still
     * standing on its kernel stack, and the old thread then writes the stack
     * pointer it is leaving into what is now somebody else's slot. The
     * running ones are told to leave and release their own slots; the rest
     * are given up here. */
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (threads[i].proc != p || &threads[i] == t) {
            continue;
        }
        if (on_a_hart(i)) {
            set_state(i, THREAD_DYING);
            threads[i].told_to_end = true;
            make_it_leave(i);
        } else {
            abandon_held(&threads[i]);
        }
    }
    if (t != NULL && t->proc == p) {
        /* This thread is on this hart, so its slot is released by the
         * scheduling loop once the switch has left its stack. */
        set_state(slot_of(t), THREAD_DYING);
        yield_to_scheduler();
    }
}

/* Says which harts are still in the scheduling loop and what each is
 * running.
 *
 * `uspace_run` waits for every hart to leave before freeing anything they
 * might be standing on, and that wait is unbounded by design — there is
 * nothing better to do than wait. But a hart that never leaves makes the
 * machine stop with **no output at all**, which is the least diagnosable
 * state this kernel has: it looks exactly like a wedged board. One print of
 * who is still there turns it into a report. */
void sched_report_joined(void) {
    uint32_t next = 0, serving = 0;
    uint64_t owner = 0;
    klock_state(&next, &serving, &owner);
    kprintf("sched: over %u; klock next %u serving %u owner %llu\n", process_over ? 1u : 0u, next,
            serving, (unsigned long long)owner);
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        uint32_t t = harts[i].current;
        if (!harts[i].joined) {
            continue;
        }
        kprintf("sched: hart %u joined, idle %u, armed %llu ns, tid %llu state %u\n", i,
                harts[i].idle ? 1u : 0u, (unsigned long long)timer_armed_ns_of(i),
                t == SCHED_NO_THREAD ? 0ull : (unsigned long long)threads[t].tid,
                t == SCHED_NO_THREAD ? 0u : (unsigned)states[t]);
    }
}

uint32_t sched_joined_harts(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        n += harts[i].joined ? 1u : 0u;
    }
    return n;
}

bool sched_wants_harts(void) {
    return accepting_harts;
}

void sched_set_accepting(bool on) {
    accepting_harts = on;
}

/* Whether anything could still make progress: a runnable thread, or one
 * blocked with a deadline the clock will reach. */
static bool something_can_progress(void) {
    if (wanting != 0 && !walk_every_slot) {
        return true; /* somebody runs or wants to: the usual answer, without a walk */
    }
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] == THREAD_RUNNABLE || states[i] == THREAD_RUNNING) {
            return true;
        }
        if (states[i] == THREAD_BLOCKED && threads[i].futex_deadline != 0) {
            return true;
        }
    }
    return false;
}

/* Reports a deadlock instead of hanging on it.
 *
 * Every thread blocked with no deadline means nothing will ever wake any of
 * them: a program that has deadlocked, or a kernel that lost a wake-up. The
 * ARM project needed a flag to find exactly this, because a lost wakeup is
 * indistinguishable from a wedged machine from outside — so this is on by
 * default and says which it was. Ten seconds, because a short threshold
 * would fire on a machine that is merely slow. */
#define DEADLOCK_TICKS 1000u

/* How long past its deadline a blocked thread has to be before it counts as
 * a wake-up that was lost rather than one that is late. A second is three
 * orders of magnitude past anything this kernel schedules. */
#define OVERDUE_NS 1000000000ull

/* Reports a thread whose deadline has long passed and which is still
 * blocked.
 *
 * **The gap the deadlock detector leaves.** That one only fires when every
 * thread is blocked with *no* deadline, because a deadline means something
 * will happen — so a thread blocked on a deadline the clock went past is
 * invisible to it, and the machine hangs in total silence with
 * `something_can_progress` answering "yes" for ever. That is exactly the
 * shape of a lost wake-up, and it is what a timed wait is for: finding it
 * cost several board runs where the only evidence was no output at all.
 *
 * It complements `sched_lost_deadlines`, which asks whether a deadline is
 * *armed* on some hart. This asks whether one that was armed ever
 * **arrived**, which is a different failure and the one that hangs. */
/* Every hart's timer state, for the first few overdue wakes: which hart
 * should have taken the deadline, and what it was doing instead. */
static void report_harts_for_overdue(uint64_t now) {
    static uint32_t reports;
    if (reports++ >= 3u) {
        return;
    }
    for (uint32_t k = 0; k < SMP_MAX_HARTS; k++) {
        const struct hartstate *h = &harts[k];
        uint64_t armed = timer_armed_ns_of(k);
        if (!h->joined) {
            continue;
        }
        kprintf("sched:   hart %u: current %u idle %u untimed %u backstop %u armed %lld ms from now, "
                "%llu timer irqs\n", k, h->current, h->idle, h->untimed, h->backstop,
                armed == 0 ? -1LL : (long long)((int64_t)(armed - now) / 1000000),
                (unsigned long long)timer_interrupts_of(k));
    }
}

/* When the machine last went on after the debugger held it; a deadline that
 * passed meanwhile is late from then, not from when it was due. */
static uint64_t went_on_at;

void sched_machine_went_on(uint64_t now) {
    went_on_at = now;
}

static void watch_for_overdue_wakes(uint64_t now) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        uint64_t at = threads[i].futex_deadline;
        uint64_t since = at > went_on_at ? at : went_on_at;
        if (states[i] != THREAD_BLOCKED || at == 0 || now < since + OVERDUE_NS) {
            continue;
        }
        kprintf("\nsched: **tid %llu is %llu ms past its deadline and still blocked**"
                " (waiting on %llx)\n",
                (unsigned long long)threads[i].tid, (unsigned long long)((now - at) / 1000000u),
                (unsigned long long)(uintptr_t)threads[i].wait_chan);
        report_harts_for_overdue(now);
        /* Woken, because the report is worth more than the hang and a
         * spurious wake is something every caller of a timed wait already
         * has to handle. */
        place_on_runqueue(i);
        threads[i].woken = false;
    }
}

static void watch_for_deadlock(void) {
    if (something_can_progress()) {
        idle_ticks = 0;
        return;
    }
    if (sched_live_threads() == 0 || deadlock_reported) {
        return;
    }
    if (++idle_ticks < DEADLOCK_TICKS) {
        return;
    }
    deadlock_reported = true;
    kprintf("\nsched: every one of %u threads is blocked with no deadline — nothing can wake"
            " them, so this is a deadlock rather than a slow machine\n",
            sched_live_threads());
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] == THREAD_BLOCKED) {
            kprintf("sched:   tid %llu waits on %llx\n", (unsigned long long)threads[i].tid,
                    (unsigned long long)threads[i].futex_addr);
        }
    }
}

static uint32_t ticks_seen;
static uint32_t deadline_wakes;

uint32_t sched_deadline_wakes(void) {
    return deadline_wakes;
}

uint32_t sched_ticks_seen(void) {
    return ticks_seen;
}

/* When this hart's running thread must give way, or 0 when nothing says it
 * must. */
/* When the running thread's turn ends.
 *
 * Its share of the target period, by weight — so a nice -5 thread beside a
 * nice 0 one gets the larger slice as well as being chosen more often. The
 * floor is the old fixed quantum: below it a slice costs more in switching
 * than it delivers, so the period stretches instead (`fair_slice_ns`).
 *
 * Zero when nothing else is runnable, which is what dynamic ticks need: a
 * thread with no competition is not taking a turn from anybody and there is
 * nothing to interrupt it for. */
/* Whether another runnable real-time thread shares this one's priority —
 * the only thing a round-robin quantum is for. */
static bool rt_peer_waiting(uint32_t slot) {
    for (uint32_t i = next_of(runnable_bits, 0); i < SCHED_MAX_THREADS; i = next_of(runnable_bits, i + 1u)) {
        if (i != slot && states[i] == THREAD_RUNNABLE &&
            threads[i].rt_priority == threads[slot].rt_priority) {
            return true;
        }
    }
    return false;
}

/* Whether any runnable real-time thread outranks the one in `slot`. A fair
 * thread is outranked by every real-time thread. */
static bool outranked(uint32_t slot) {
    uint32_t mine = threads[slot].rt_priority;
    for (uint32_t i = next_of(runnable_bits, 0); i < SCHED_MAX_THREADS; i = next_of(runnable_bits, i + 1u)) {
        if (states[i] == THREAD_RUNNABLE && threads[i].rt_priority > mine) {
            return true;
        }
    }
    return false;
}

static uint64_t slice_deadline(const struct hartstate *h) {
    uint64_t slice;
    if (h->current == SCHED_NO_THREAD) {
        return 0;
    }
    /* **A real-time thread is not on a clock.**
     *
     * `SCHED_FIFO` runs until it blocks or yields — a slice would be the
     * proportional share the class exists to escape. `SCHED_RR` gets a
     * quantum, but only against another real-time thread of its *own*
     * priority: being preempted for a lower-priority one would invert the
     * order the class promises.
     *
     * Either way, a higher-priority thread becoming runnable preempts it,
     * and that happens on the wake rather than on a timer — see
     * `preempt_for_rt`. Nothing here needs to poll for it. */
    if (threads[h->current].rt_priority != 0) {
        if (!threads[h->current].rt_round_robin || !rt_peer_waiting(h->current)) {
            return 0;
        }
        return h->slice_started + SCHED_RR_QUANTUM_NS;
    }
    if (runnable_count() < 2u) {
        return 0;
    }
    slice = fair_slice_ns(threads[h->current].weight, total_weight(),
                          SCHED_TARGET_LATENCY_NS, SCHED_SLICE_NS);
    return h->slice_started + slice;
}

/* **The invariant that makes a lost deadline loud.**
 *
 * With a one-shot timer, every sleeper in the system depends on some hart
 * holding a comparator value at or before its deadline. If none does, the
 * machine is not slow — it is stopped, and nothing will restart it. That is
 * a hang with no output, which is the hardest kind of bug there is.
 *
 * So it is checked rather than reasoned about: whenever a hart is about to
 * stop looking (entering `wfi`, or running a thread with no timer of its
 * own), the soonest deadline anybody waits for must be armed somewhere. The
 * tolerance is one granularity, because arming rounds up.
 *
 * Reported once and counted, not panicked: the report is what a run leaves
 * behind, and a kernel that stops on the first one cannot show how often it
 * happens or whether a fix moved the number.
 */
static void check_deadline_is_armed(const char *where) {
    uint64_t soonest = earliest_deadline();
    uint64_t chores = timer_housekeeping_due(), now;
    /* The beat counts: a lost one is a polled device that has stopped and a
     * protocol whose timers never fire, which is as silent as a lost sleep. */
    if (chores != 0 && (soonest == 0 || chores < soonest)) {
        soonest = chores;
    }
    /* **A deadline that has come is not lost**: its sleeper is woken by the tick that is armed for
     * the next moment, and an arming made now rounds up from now, not from a time gone by. Judged
     * from the deadline itself, three were "lost" in every start of a browser, each 50 to 110 µs
     * past (2026-12-29). */
    now = timer_ns();
    if (soonest == 0 || armed_somewhere(soonest > now ? soonest : now)) {
        return;
    }
    report_lost_deadline(where, soonest);
}

/* The report half of the check above, separate so that the check itself is
 * the condition and nothing else.
 *
 * **Kept, not printed**: this runs under the scheduler's lock, and a line on
 * the serial console is 9.7 ms at its speed, with every hart that needs the
 * run state spinning behind it and the timer's interrupt among them (plan
 * K4.2, 2026-12-29: the longest wait for the scheduler's lock there was).
 * `/proc/schedlock` shows the first three. */
static struct lost_deadline {
    const char *where;
    uint64_t soonest, now, armed[SMP_MAX_HARTS];
} lost_deadline_kept[3];

static void report_lost_deadline(const char *where, uint64_t soonest) {
    struct lost_deadline *l = &lost_deadline_kept[lost_deadlines < 3u ? lost_deadlines : 0u];
    lost_deadlines++;
    if (lost_deadlines > 3u) {
        return;
    }
    *l = (struct lost_deadline){.where = where, .soonest = soonest, .now = timer_ns()};
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        l->armed[h] = timer_armed_ns_of(h);
    }
}

/* The lost deadlines kept, a line each, for /proc/schedlock. */
static uint32_t lost_deadlines_report(char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "lost_deadlines: %u\n", lost_deadlines);
    for (uint32_t i = 0; i < 3u && i < lost_deadlines && at < room; i++) {
        const struct lost_deadline *l = &lost_deadline_kept[i];
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "lost_deadline: at %s soonest %llu now %llu armed", l->where,
                                      (unsigned long long)l->soonest, (unsigned long long)l->now);
        for (uint32_t h = 0; h < SMP_MAX_HARTS && at < room; h++) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, " %llu", (unsigned long long)l->armed[h]);
        }
        at += at < room ? (uint32_t)kfmt_snprintf(out + at, room - at, "\n") : 0u;
    }
    return at < room ? at : room;
}

/* **When housekeeping is next due, for the one hart that owns it.**
 *
 * Zero for every other hart, and zero when nothing has registered any — a
 * machine with no polled device pays no periodic interrupt at all, which is
 * most of why a single busy thread can run for ten seconds undisturbed.
 *
 * Hart index 0 owns it. Any fixed choice would do; what matters is that it
 * is **one** hart, because the whole point is not paying the beat four
 * times. An idle hart is the ideal owner and this one usually is: it has no
 * thread to interrupt, so the interrupt costs a wake from `wfi` rather than
 * a thread's slice. */
/* **The beat, but only for a hart that has stopped anyway.**
 *
 * A hart running a thread does not arm for housekeeping: it would charge
 * that thread an interrupt every 10 ms for work the thread did not ask for,
 * and with one runnable thread per hart there is no competition to justify
 * interrupting it at all. An idle hart arms instead — the interrupt costs it
 * a wake from `wfi`, which is what it is for.
 *
 * The exception is a hart that would otherwise be **untimed**: if every hart
 * is running a thread with no competition, nobody is idle, nobody would arm,
 * and the beat would stop. That case arms rather than disarming, so the
 * beat is always somebody's — and `check_deadline_is_armed` says so out loud
 * if this reasoning is ever wrong. */
static uint64_t housekeeping_deadline(const struct hartstate *h) {
    uint64_t chores = timer_housekeeping_due();
    (void)h;
    if (chores == 0) {
        return 0;
    }
    /* **One hart, and whichever one is free to take it.**
     *
     * The rule is only "is anybody already armed for it?" — the first to
     * arrive claims the beat and the rest see it covered, which is what
     * stops every idle hart waking for the same one (measured: 992
     * interrupts each on three idle harts, against 1200 for the machine
     * when one takes it).
     *
     * It used to also require the hart to be **idle**, and that was wrong
     * in the case where no hart is: every hart armed for its own slice,
     * all of those later than the beat, and the beat simply ran late. The
     * invariant found it — 152 reports in one run, each naming a deadline
     * 5 ms sooner than anything armed — which is what the invariant is for
     * and the reason it reports rather than being reasoned about.
     *
     * The cost of the fix is that a busy hart sometimes takes a beat
     * interrupt. That is the right trade: the beat is what drives a polled
     * network and a terminal, and a late beat is a late keystroke. */
    return armed_covering(chores, smp_hart_index()) ? 0u : chores;
}

/* Whether a hart's comparator already covers `deadline`, ignoring hart
 * `except` — pass `SMP_MAX_HARTS` to ask about all of them. The tolerance is
 * one granularity, because arming rounds up.
 *
 * The exclusion matters: a hart asking "does anyone else have this?" must
 * not count its own arm, or it answers yes to itself, stops arming, and the
 * deadline it was holding is lost on the next arm. */
static bool armed_covering(uint64_t deadline, uint32_t except) {
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        uint64_t armed = i == except ? 0u : timer_armed_ns_of(i);
        if ((armed != 0 && armed <= deadline + TIMER_GRANULARITY_NS) || (i != except && timer_serving_of(i))) {
            return true; /* armed for it, or in its tick now: what is due is being seen to */
        }
    }
    return false;
}

static bool armed_somewhere(uint64_t deadline) {
    return armed_covering(deadline, SMP_MAX_HARTS);
}

/* The soonest of the three things that can be due, or 0 for none of them. */
static uint64_t next_deadline(const struct hartstate *h) {
    uint64_t when = slice_deadline(h);
    uint64_t chores = housekeeping_deadline(h);
    uint64_t sleeper = earliest_deadline();
    if (chores != 0 && (when == 0 || chores < when)) {
        when = chores;
    }
    if (sleeper != 0 && (when == 0 || sleeper < when)) {
        when = sleeper;
    }
    return when;
}

/* **Nothing is due: what that means depends on what the hart is doing.**
 *
 * Running a thread with nobody waiting for the hart — genuinely no timer.
 * This is the case Phase 1 measures: one busy task takes *no* timer
 * interrupts, and arming anything here would be the periodic tick back
 * under another name. Measured at one interrupt in ten seconds, against
 * 1001 for the periodic clock.
 *
 * The exception is the beat. If housekeeping is registered and no hart is
 * armed for it, this hart takes it even though it is running a thread —
 * because the alternative is a polled device that stops. That happens only
 * when **no hart is idle**, since an idle one arms for the beat in
 * preference; so the thread pays for it only when every hart is busy, and
 * then only once per beat across the machine.
 *
 * Idle — a backstop, long enough to cost nothing (ten times a second on a
 * hart with nothing to do) and counted, so a missed poke is a number rather
 * than a machine that stopped.
 */
static void stop_the_clock(struct hartstate *h) {
    uint64_t chores = timer_housekeeping_due();
    if (h->current != SCHED_NO_THREAD) {
        if (chores != 0 && !armed_somewhere(chores)) {
            h->backstop = false;
            timer_arm_at(chores);
            return;
        }
        h->untimed = true;
        timer_disarm();
        return;
    }
    h->backstop = true;
    timer_arm_at(timer_ns() + IDLE_BACKSTOP_NS);
}

/* How far ahead a re-armed deadline is put when its own moment has passed.
 *
 * Small enough to be "immediately" for anything waiting, large enough that
 * the comparator is reliably ahead of the clock when it is written. */
#define TIMER_MIN_AHEAD_NS 50000ull /* 50 us */

/* **The timer is not worked out again while what it was armed for still holds** (2026-12-28): the
 * same thread in the same slice, nothing that matters changed since (`arming_changes`), and less than
 * a millisecond ago (the beat's hooks are asked afresh at least that often). The way back to a
 * program asked every time: 1.3 us under the kernel lock, 1.8 million times in two minutes. */
#define ARMING_STANDS_NS 1000000ull

static bool the_arming_stands(const struct hartstate *h) {
    bool stands = h->armed_at == arming_changes + 1u && h->armed_for == h->current &&
                  h->armed_slice == h->slice_started && timer_ns_recent() - h->armed_ns < ARMING_STANDS_NS;
    armings_that_stood += stands ? 1u : 0u, armings_worked_out += stands ? 0u : 1u;
    return stands;
}

static void arm_the_timer_held(struct hartstate *h);

void sched_arm_timer(void) {
    struct hartstate *h = me();
    uint32_t hart = smp_hart_index();
    bool held = hart < SMP_MAX_HARTS && holds_the_lock(hart);
    /* **Nothing at all unless this scheduler owns the timer.** With the
     * periodic clock still running, arming and disarming here fights it:
     * the comparator holds whatever the periodic schedule last set, and
     * this would overwrite it or mask the interrupt that drives it. One
     * owner at a time. */
    if (!dynticks_wanted) {
        return;
    }
    if (the_arming_stands(h)) {
        return;
    }
    /* **Under the scheduler's lock**: working the answer out reads the sleepers' deadlines and drops
     * the stale ones, and since stage 3 a thread enters its deadline with that lock alone
     * (`sched_futex_wait_user_free`). Before, every such writer held the kernel lock, as this
     * caller does; a film stuttered (100 to 400 frames of 600) on timers armed from a heap read while
     * it was being written. */
    if (!held && hart < SMP_MAX_HARTS) {
        take_the_lock(hart);
    }
    arm_the_timer_held(h);
    if (!held && hart < SMP_MAX_HARTS) {
        give_the_lock(hart);
    }
}

static void arm_the_timer_held(struct hartstate *h) {
    uint64_t when;
    h->armed_at = arming_changes + 1u; /* before the answer is worked out: a change during it is seen next time */
    h->armed_for = h->current, h->armed_slice = h->slice_started, h->armed_ns = timer_ns_recent();
    when = next_deadline(h);
    h->untimed = false;
    /* **What this hart decided to arm for, when a sleeper is waiting.**
     *
     * The tick runs, a parent sits blocked with a deadline a second away,
     * and the sweep never finds it due — so the clock stops in between, and
     * the only place that can happen is here. Printed only when there *is* a
     * sleeper to miss, so the cap is not spent on the ordinary idle. */
    if (when == 0) {
        /* **The one branch that deliberately stops the clock**, and whether
         * it is taken while something is waiting on a deadline is a yes-or-no
         * question I kept describing as the next step without asking it.
         *
         * If it fires with a sleeper outstanding, that sleeper's deadline can
         * never arrive — which is exactly the observed hang: a parent blocked
         * in `wait4` with a one-second deadline, ticks running and then not,
         * and nothing within 100 ms of the deadline. */
        stop_the_clock(h);
        return;
    }
    h->backstop = false;
    note_past_arm(h, when);
    timer_arm_at(when);
    /* **Whether this hart can actually take the interrupt it just armed.**
     *
     * Eliminated already: the clock is never deliberately stopped with a
     * sleeper waiting, and the lost-deadline invariant — which asks whether
     * the soonest deadline is armed *somewhere* — reads zero in every
     * hanging run. So the deadline is armed and the interrupt does not
     * arrive, and what is left is the hart's own enable bit.
     *
     * This tree has had exactly this bug once before, the other way round:
     * software interrupts were enabled on the secondaries and not on the
     * boot hart, and it cost nothing until the first poke aimed at a busy
     * hart. `SIE_STIE` is bit 5 of `sstatus`'s companion. Said once per
     * hart, because the answer cannot change after boot. */
    {
        static uint64_t told;
        uint32_t me_index = smp_hart_index();
        if ((told & (1ull << (me_index & 63u))) == 0) {
            uint64_t sie = 0;
            __asm__ volatile("csrr %0, sie" : "=r"(sie));
            told |= 1ull << (me_index & 63u);
            /* Only the wrong answer is said: the right one was four lines of
             * console time under the lock in every program's first moments. */
            if ((sie & (1ull << 5)) == 0) {
                kprintf("clock: hart %u armed at %llu; sie %llx, timer **DISABLED**\n", me_index,
                        (unsigned long long)when, (unsigned long long)sie);
            }
        }
    }
    check_deadline_is_armed(h->current == SCHED_NO_THREAD ? "idle" : "running");
}

/* A sleeper whose deadline came: on the run queue, and said to have been
 * woken by the clock and by nobody. */
static void wake_at_its_deadline(uint32_t i, uint64_t now) {
    place_on_runqueue(i);
    threads[i].woken = false;
    threads[i].futex_addr = 0;
    threads[i].deadline_woke_ns = now;
    deadline_wakes++;
}

/* Every sleeper whose deadline has come, found by asking each slot. */
static bool wake_the_due_by_walking(uint64_t now) {
    bool expired = false;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (states[i] == THREAD_BLOCKED && threads[i].futex_deadline != 0 &&
            now >= threads[i].futex_deadline) {
            wake_at_its_deadline(i, now);
            expired = true;
        }
    }
    return expired;
}

/* The same, from the heap: only those that are due are touched. */
static bool wake_the_due(uint64_t now) {
    bool expired = false;
    for (uint32_t i = take_a_due_sleeper(now); i != DEADLINES_NONE; i = take_a_due_sleeper(now)) {
        wake_at_its_deadline(i, now);
        expired = true;
    }
    return expired;
}

/* **The tick's part in the scheduler is one entry** (plan K4.2, stages 2d and 2e): what it reads and
 * changes (who runs here and whether its slice is over, the counts against a walk, the sleepers
 * whose time has come) is changed by harts that hold no kernel lock, so the kernel lock the timer
 * interrupt is taken under no longer covers it. The counts' check found 432 "drifts" in five
 * minutes without this: a walk made while another hart claimed a thread. */
void sched_tick(void) {
    SCHED_ENTRY;
    uint64_t now = timer_ns();
    klock_tag(KLOCK_TAG_STEP + 0x141u); /* the tick's breadcrumbs, for a long hold's trail: the scheduler's lock is had */
    struct hartstate *h = me();
    bool expired = false;
    h->armed_at = 0; /* what it was armed for has come: armed anew on the way out */
    ticks_seen++;
    note_past_arm_fired(h);
    /* **The slice ends here, not on a periodic clock.** Without a tick
     * counting down, the only thing that knows a thread has had its turn is
     * this comparison against when the turn started. */
    if (h->current != SCHED_NO_THREAD && outranked(h->current)) {
        h->preempt_pending = true;
    } else if (h->current != SCHED_NO_THREAD) {
        uint64_t ends = slice_deadline(h);
        /* Agreeing with `slice_deadline` rather than re-deriving it: the two
         * used to share a constant, and a per-thread slice is computed. A
         * preemption test that disagreed with the deadline it was armed for
         * would fire early for light threads and late for heavy ones. */
        h->preempt_pending = ends != 0 && now >= ends;
    }
    /* **Was this hart's wake the backstop, with work already waiting?**
     * Then a poke was lost: something made a thread runnable and did not
     * tell a hart that had stopped looking, and only the timeout saved it.
     *
     * All three conditions are needed. Without `backstop` this counts an
     * idle hart's legitimate wake for a sleeper's deadline; without
     * `waiting_count` it counts threads already running on other harts. */
    if (h->current == SCHED_NO_THREAD && h->backstop && waiting_count() > 0) {
        missed_pokes++;
    }
    klock_tag(KLOCK_TAG_STEP + 0x142u);
    watch_for_deadlock();
    /* With the heap the walk for late wakes is the net under it, and need
     * not be paid at every tick: a sleeper it finds is a second
     * late, and one tick in 64 still finds it. */
    if (ticks_seen % 64u == 0) {
        check_the_counts();
    }
    if (deadlines_by == SCHED_DEADLINES_BY_SCAN || ticks_seen % 64u == 0) {
        watch_for_overdue_wakes(now);
    }
    klock_tag(KLOCK_TAG_STEP + 0x143u);
    expired = deadlines_by == SCHED_DEADLINES_BY_SCAN ? wake_the_due_by_walking(now) : wake_the_due(now);
    klock_tag(KLOCK_TAG_STEP + 0x144u);
    if (expired) {
        poke_idle_harts();
    }
    klock_tag(KLOCK_TAG_STEP + 0x145u);
    /* Nothing more: `sched_arm_timer` works out what this hart is waiting
     * for next, and the trap path calls it on the way out. */
}

/* Whether the tick asked for a switch, cleared by asking. Preemption
 * happens on the way *out* of a trap and not inside the interrupt handler,
 * because switching from inside an interrupt would resume the other thread
 * with the interrupt still unacknowledged. */
/* Whether the kernel preempts a thread that has not asked to yield.
 *
 * **A diagnostic, and the one that matters most now.** With it off, a thread
 * runs until it blocks, exits or is ended — the tick still arrives, still
 * keeps time and still wakes sleepers, but it never takes the hart away. So
 * threads still switch, and they switch at points the *thread* chose.
 *
 * It separates "a context switch happens" from "a context switch happens at
 * an arbitrary instruction". Everything a switch must preserve is the same
 * either way; what differs is whether the thread was in the middle of
 * something when it was taken. That is the difference between a bug in what
 * a switch saves and a bug in when it is allowed to occur. */

void sched_set_preemption(bool on) {
    preempt_involuntarily = on;
}

/* **Whether the way back to a program has nothing to do here**: nobody asked this thread to end, to
 * freeze or to give the hart up, and the hart's timer is armed for what still holds. With the signals'
 * own "nothing to deliver" (`signal_return_is_plain`), `on_user_return` then leaves at once. Asked with
 * the kernel lock held, as everything it reads is written. Only with `minikern.plainreturn`: the Go
 * gate failed once in four boots with it on (an editor over ssh that never showed what was typed) and
 * that is not explained, so every return goes the whole way until it is. */
bool sched_return_is_plain(void) {
    const struct hartstate *h = me();
    const struct thread *t = running_thread();
    bool plain = !every_return_in_full && t != NULL && !h->preempt_pending && !t->told_to_end && !t->freeze &&
                 (!dynticks_wanted || h->armed_at == arming_changes + 1u);
    plain_returns += plain ? 1u : 0u, full_returns += plain ? 0u : 1u;
    return plain;
}

bool sched_take_preempt_request(void) {
    struct hartstate *h = me();
    bool want = h->preempt_pending;
    h->preempt_pending = false;
    return want && preempt_involuntarily;
}

void sched_shutdown(void) {
    SCHED_ENTRY;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (is_kernel_thread(i)) {
            continue; /* it waits for the next program's run */
        }
        if (threads[i].owns_stack && threads[i].kstack != 0) {
            mem_free_pages(threads[i].kstack, KSTACK_PAGES);
        }
        end_interest(&threads[i]);
        threads[i] = (struct thread){0};
        set_state(i, THREAD_FREE);
    }
}

/* ── the freezer (plan S1.3) ────────────────────────────────────────────── */

static uint64_t freezes;
static uint64_t thaws;

/* Whether slot `i` is a program's thread that is alive. */
static bool a_programs_live_thread(uint32_t i) {
    return states[i] != THREAD_FREE && states[i] != THREAD_DYING && !is_kernel_thread(i) &&
           threads[i].proc != NULL;
}

void sched_freeze_all(void) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (!a_programs_live_thread(i)) {
            continue;
        }
        threads[i].freeze |= FREEZE_ALL;
        if (states[i] == THREAD_RUNNING) {
            make_it_leave(i); /* to its next return to user mode, where it pauses */
        }
    }
    freezes++;
    freezer_on = true;
    poke_idle_harts();
}

/* A thread let go of one reason: runnable again when none is left, or
 * stopped if a SIGSTOP came meanwhile. */
static void let_go(uint32_t i, uint8_t reason) {
    SCHED_ENTRY;
    threads[i].freeze &= (uint8_t)~reason;
    if (threads[i].freeze != 0u || states[i] != THREAD_FROZEN) {
        return;
    }
    if (threads[i].stop_after_thaw) {
        threads[i].stop_after_thaw = false;
        set_state(i, THREAD_STOPPED);
        return;
    }
    place_on_runqueue(i);
}

void sched_thaw_all(void) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (a_programs_live_thread(i)) {
            let_go(i, FREEZE_ALL);
        }
    }
    thaws++;
    freezer_on = false;
    poke_idle_harts();
}

/* Frozen enough: paused by the freezer or a stop, or asleep in a wait that
 * holds nothing — it will pause on its way out when woken. */
static bool frozen_enough(uint32_t i) {
    return threads[i].holds == 0 &&
           (states[i] == THREAD_FROZEN || states[i] == THREAD_STOPPED || states[i] == THREAD_BLOCKED);
}

/* Whether slot i is a live thread of process pid. */
static bool a_thread_of(uint32_t i, uint32_t pid) {
    return a_programs_live_thread(i) && uspace_pid_of(threads[i].proc) == pid;
}

uint32_t sched_freeze_process(uint32_t pid) {
    uint32_t asked = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (!a_thread_of(i, pid)) {
            continue;
        }
        threads[i].freeze |= FREEZE_ONE;
        if (states[i] == THREAD_RUNNING) {
            make_it_leave(i);
        }
        asked++;
    }
    poke_idle_harts();
    return asked;
}

uint32_t sched_thaw_process(uint32_t pid) {
    uint32_t let = 0;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (a_thread_of(i, pid) && (threads[i].freeze & FREEZE_ONE) != 0u) {
            let_go(i, FREEZE_ONE);
            let++;
        }
    }
    poke_idle_harts();
    return let;
}

uint64_t sched_first_unfrozen(void) {
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (a_programs_live_thread(i) && threads[i].freeze && !frozen_enough(i)) {
            return threads[i].tid;
        }
    }
    return 0u;
}

void sched_freeze_if_asked(void) {
    SCHED_ENTRY;
    struct thread *t = running_thread();
    if (t == NULL || !t->freeze || t->holds != 0) {
        return;
    }
    set_state(slot_of(t), THREAD_FROZEN);
    yield_to_scheduler(); /* back here after the thaw, on whichever hart */
}

void sched_freezer_counts(uint64_t *freezes_out, uint64_t *thaws_out) {
    *freezes_out = freezes;
    *thaws_out = thaws;
}
