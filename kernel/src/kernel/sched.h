/* sched — threads, and what makes a Go program possible.
 *
 * A Go runtime is not optional about this. It starts a thread during
 * initialisation and then **waits on a futex for that thread to run**: a
 * kernel with one thread does not run Go slowly, it deadlocks before
 * `main`. That is the shape of the dependency, and it is why this exists
 * rather than being deferred until something needed concurrency.
 *
 * The model is the simple, real one:
 *
 *   - Threads share one address space. `clone` with `CLONE_VM` makes a
 *     thread, not a process; this kernel makes nothing else.
 *   - Each thread has **its own kernel stack**, because a thread blocked in
 *     the kernel has a kernel call stack that must survive while another
 *     thread runs on the same hart. One kernel stack for all threads is the
 *     design mistake this is written to avoid.
 *   - Switching is `context_switch`: the callee-saved registers and the
 *     stack pointer, which is all a C call expects to survive.
 *   - Scheduling is round-robin, preempted by the timer tick.
 *
 * It is a scheduler for one hart. SMP comes later, and the lock that will
 * be needed then is called out where it belongs rather than pretended to.
 */
#ifndef MINIKERN_KERNEL_SCHED_H
#define MINIKERN_KERNEL_SCHED_H

#include <stdbool.h>
#include <stdint.h>

#include "arch/riscv/trap.h"
#include "core/sigrules.h"
#include "core/types.h"

/* A process, defined in `uspace.h`. Declared here rather than included,
 * because `uspace.h` needs this header's thread types: the two know about
 * each other and neither owns the other. */
struct uproc;

/* A thread's signal state.
 *
 * **Per thread, and that is not a detail.** The mask and the alternate stack
 * belong to a thread, not to a process: a runtime blocks signals around a
 * critical section on the thread that is in it, and gives each thread its
 * own handler stack. Sharing either is a bug that shows up as corrupted user
 * data rather than as anything about signals — two threads taking a signal
 * at once ran their handlers on the same stack and clobbered each other's
 * saved registers, and the symptom was a Go program panicking with
 * "WaitGroup misuse" on code that misuses nothing. It took a 36-run stress
 * loop to see it once.
 *
 * The *actions* are the process's, which is correct: a handler is installed
 * for the program, not for a thread.
 *
 * One pending fault's address rather than an array: a second fault while one
 * is pending means the process is dying anyway. */
struct thread_signals {
    uint64_t blocked;
    uint64_t pending;
    uint64_t altstack_sp;
    uint64_t altstack_size;
    int32_t altstack_flags;
    struct sig_origin origin[SIG_ORIGINS];
    uint16_t queued[SIG_REALTIMES]; /* how many more of each real-time one wait */
    uint64_t waiting; /* what `rt_sigtimedwait` is asleep for: it wakes blocked or not */
    /* A call a signal ended (KERR_INTR), to be made again when no handler
     * runs or the one that does has SA_RESTART. */
    bool restart;
    uint64_t restart_a0; /* its first argument, which the result replaced */
    virt_t restart_pc;   /* its `ecall` */
    /* The signal number of a pending **fault**, which may not be ignored or
     * blocked away: the faulting instruction would be retried for ever. 0
     * when none is pending. */
    uint32_t forced;
    /* A mask to put back once a handler has run, or on the way to user
     * mode if none does: `ppoll`/`pselect6` keep their temporary mask until
     * then, so the signal that interrupted them is the one delivered. */
    uint64_t saved_mask;
    bool restore_mask;
};

/* Go starts one thread per CPU it believes in, plus a few: a handful is
 * enough while `sched_getaffinity` reports one CPU, and running out is
 * reported as `EAGAIN` rather than ignored. */
/* How many threads can exist at once.
 *
 * Sixteen was comfortable for a program with a handful of threads and is not
 * comfortable for a Go runtime: it starts an M per busy P, plus the garbage
 * collector's workers, plus `sysmon`, and it creates and retires them
 * freely. A `clone` that fails is not a slowdown — the runtime treats it as
 * fatal ("failed to create new OS thread") — so the table has to be sized
 * for the runtime's appetite rather than the program's.
 *
 * **Sixty-four was not enough for a userland, and the board said so in the
 * least helpful way available.** A Go runtime keeps several OS threads per
 * process — an M per busy P, plus the garbage collector's and the network
 * poller's — so QuokkaOS's init plus four Go services exhausted the table.
 * What a program saw was `fork/exec: resource temporarily unavailable`,
 * which is `EAGAIN` from `spawn`, which is indistinguishable from the three
 * other things that answer `EAGAIN` on that path. It took a kprintf in each
 * of them to find out which.
 *
 * Two hundred and fifty-six, at four pages of kernel stack each, is four
 * megabytes on a machine with eight gigabytes — and it is the difference
 * between a kernel that can host a handful of Go programs and one that
 * cannot. The table is still fixed: a limit that is reached and says which
 * limit it was beats an allocator that fails somewhere less obvious.
 *
 * **Five hundred and twelve, with `PROC_MAX` at 64** (2026-12-16): a Go
 * program starts several threads, so 64 processes at ~8 threads each need
 * this many. An entry is 448 bytes; the kernel stack is only held while the
 * thread lives. Not larger, because picking the next thread scans the table
 * with the kernel lock held. */
#define SCHED_MAX_THREADS 512u

/* What `prctl(PR_SET_NAME)` keeps, the terminator included. */
#define THREAD_NAME_BYTES 16u

/* Starts the scheduler and makes the process's first thread, which enters
 * user mode at `frame`'s `sepc` with `frame`'s registers and `sp`. Reports
 * its thread id.
 *
 * The first thread is an **ordinary** thread. It used to be the stack
 * `uspace_run` was called on, which made it the only one another hart could
 * not run — and with four harts that exception had to go. */
int sched_init(struct uproc *proc, const struct trapframe *frame, uint64_t sp, uint64_t *tid);

/* One hart's scheduling loop: claim a runnable thread, run it, repeat until
 * the process is over. **Every** hart runs this, the one that started the
 * process included, which is what makes a thread runnable anywhere. */
void sched_run(void);

/* Ends **one process**: every thread of it is dropped, and the harts' loops
 * leave only if it was the process they were started for. Does not return
 * when called from a thread of that process.
 *
 * The distinction appeared with the second process. "End the process" used
 * to mean "stop the machine", which is right when there is one and wrong the
 * moment a child exits: a child ending must leave its parent running. */
void sched_exit_proc(struct uproc *p, bool is_root);

/* Takes `p`'s table out of every hart's record of what it has loaded, and
 * out of this hart's `satp` if it is there — called before the table is
 * torn down. Another hart cannot be running on it: its threads are off
 * every hart by then, and an idle hart has already released it (see
 * `unload_before_idling`). Clearing the record matters even so, because a
 * process slot is reused, and a hart whose record still named the slot
 * would skip loading the new process's table and run it on the old one's. */
void sched_forget_address_space(const struct uproc *p);

/* Whether another hart has p's page table loaded now, and so may remember
 * translations from it; `vfork`'s sharers count. A hart that has not cannot:
 * loading a table forgets the one before. Under the kernel lock. */
bool sched_space_is_elsewhere(const struct uproc *p);

/* The other harts that have p's page table loaded now, as a mask of hart ids
 * for `mmu_flush_tlb_on`; `vfork`'s sharers count. Under the kernel lock. */
uint64_t sched_harts_with_space(const struct uproc *p);

/* How many harts are inside the scheduling loop. The boot hart waits for
 * this to reach zero before freeing anything a hart might still be standing
 * on. */
uint32_t sched_joined_harts(void);

/* Prints which harts are still in the scheduling loop and what they are
 * running — for the one wait in this kernel that cannot be bounded, where a
 * hart that never leaves is otherwise total silence. */
void sched_report_joined(void);

/* Whether secondary harts should join the scheduler, and the switch the boot
 * hart sets. A hart parked before a process exists has nothing to claim. */
bool sched_wants_harts(void);
void sched_set_accepting(bool on);

/* The running thread's signal state, or NULL outside a thread. The signal
 * code works through this rather than keeping its own, so that a thread's
 * mask and stack stay the thread's. */
struct thread_signals *sched_current_signals(void);

/* Raises signo on one thread (`tgkill`), waking it if it is blocked and
 * does not block the signal. False when there is no such thread. */
bool sched_raise_on_thread(uint64_t tid, uint32_t signo, struct sig_origin from);

/* How many thread switches a hart has made, by enumeration index. The
 * measurement that distinguishes "four harts available" from "four harts
 * used" — a hart that never switched never ran a thread. */
uint32_t sched_hart_switches(uint32_t hart_index);

/* How long a hart has spent with nothing to run, by enumeration index. */
uint64_t sched_hart_idle_ns(uint32_t hart_index);

/* Time on a hart, user and kernel, up to now: a thread's (false when there is
 * no such thread) and a whole process's, ended threads included. */
bool sched_thread_cpu_ns(uint64_t tid, uint64_t *ns);
uint64_t sched_process_cpu_ns(const struct uproc *p);

/* How long a hart has been in the scheduler, by enumeration index: its
 * busy time is this less its idle time, not the time since boot. */
uint64_t sched_hart_online_ns(uint32_t hart_index);

/* Every live thread's state, one line each — for a run that hung. */
void sched_report_threads(void);

/* The process the running thread belongs to, or NULL between threads.
 *
 * This is what makes processes plural: a thread belongs to a process, a hart
 * runs a thread, so "the current process" is a property of the hart and not
 * a global. It was a global while there was one process, which is exactly
 * the kind of singleton that looks like a simplification until a second one
 * appears. */
struct uproc *sched_current_proc(void);

/* The process thread `tid` belongs to, or NULL when there is no such
 * thread or it is ending. */
struct uproc *sched_proc_of(uint64_t tid);

/* Makes a thread in a **given** process, for a child's first thread. The
 * ordinary `sched_spawn` puts the new thread in the creator's process, which
 * is what `clone` with `CLONE_THREAD` means. */
int sched_spawn_in(struct uproc *proc, const struct trapframe *frame, uint64_t sp,
                   uint64_t *tid);

/* Ends every thread of a process except the calling one, which is what
 * `execve` must do before it replaces the address space: the other threads
 * were running code that is about to disappear. Reports how many ended. */
uint32_t sched_end_siblings(const struct uproc *proc);

/* Waits until no other thread of `proc` is on a hart, and reports how many
 * still are.
 *
 * The other half of `sched_end_siblings`, and without it that function was
 * only half an answer: it marks the siblings and makes them leave, and the
 * caller used to carry straight on. What a caller does next is **replace or
 * destroy the address space** — `execve` rebuilds it, `exit_group` frees it
 * — so a sibling still executing user code on another hart was running
 * against page tables being taken apart underneath it. Nothing faults: it
 * reads and writes pages that by then belong to something else.
 *
 * Bounded, and the count it returns is the caller's to act on. A thread
 * that has been told to leave and has not is a kernel bug, and continuing
 * into the teardown would be a worse answer than saying so. */
uint32_t sched_await_siblings(const struct uproc *proc);

/* One short wait (100 us) of a thread that is ending its process, for
 * something another hart must take the kernel lock to do: blocked so that
 * the hart idles, the caller's state put back (it may be dying), and the
 * lock let go once, as `sched_await_siblings` waits. */
void sched_pause_in_exit(void);

/* How many threads had to be waited off a hart, and the longest such wait
 * in microseconds. A non-zero count is the kernel reporting that it caught
 * a thread mid-flight — which is what turns this race's closing into a
 * measurement rather than an assertion. */
void sched_await_report(uint32_t *threads_waited, uint64_t *worst_us);

/* The three numbers behind that wait: pokes aimed at a hart to make it let
 * a thread go, threads actually woken by a departure, and times the waiter
 * looked again. Together they say which of the three mechanisms carried the
 * wait — the poke, the departure's wake, or the deadline behind both. */
void sched_await_detail(uint32_t *pokes, uint32_t *wakes, uint32_t *loops);

/* Makes a thread that enters user mode at `frame`'s `sepc` with `frame`'s
 * registers, except `a0`, which is 0 — the child's half of `clone`'s
 * two-faced return. Reports its thread id.
 *
 * KERR_AGAIN when the table is full, which is what a runtime retries on. */
int sched_spawn(const struct trapframe *frame, uint64_t sp, uint64_t *tid);

/* Gives up the hart to the next runnable thread, and comes back when the
 * scheduler picks this one again. A no-op when nothing else can run. */
void sched_yield_now(void);

/* The running thread starts (+1) or stops (-1) holding a lock or a device
 * (installed as irqwait's hold counter). A thread its process's exit ends
 * is not ended while it holds one: it finishes and leaves at its next wait
 * that holds nothing, or on its way back to user mode. */
void sched_hold(int32_t delta);

/* The files the running thread's call acts on (kernel/file.h, `fd_use`). True
 * when f is new among them, so that the caller owes it a hold; false without a
 * thread, for a file already there, and when there is no place left. */
struct file;
bool sched_use_file(struct file *f);

/* Moves them to out (FD_USE_MAX places) and returns how many. */
uint32_t sched_take_used_files(struct file **out);

/* Releases with nothing held, counted (a lock given by another thread than
 * the one that took it would make the per-thread count wrong). */
uint32_t sched_unbalanced_holds(void);

/* Thread creations refused because the creator's process was exiting. */
uint32_t sched_refused_dying_spawns(void);

/* Times an exit's wait for its siblings let the kernel lock go explicitly. */
uint32_t sched_lock_handovers(void);

/* Threads not resumed because their zombie process's tables were gone. */
uint32_t sched_dead_space_refusals(void);

/* Exiting threads resumed on the kernel's table after their exit freed theirs. */
uint32_t sched_kernel_table_resumes(void);

/* Threads of `proc` (other than the caller) still alive and not marked to
 * end — what an exit must never leave behind; each is printed when `report`. */
uint32_t sched_unended_siblings(const struct uproc *proc, bool report);

/* Leaves now if the running thread was ended by its process's exit and
 * holds nothing; otherwise returns. Called on the way back to user mode. */
void sched_leave_if_ended(void);

/* Whether the running thread has been told to end by its process's exit (or
 * there is none): asked without the lock by a call that then takes the
 * usual way, where it leaves. */
bool sched_current_is_ended(void);

/* Blocks the caller until someone wakes `addr`, or `deadline_ns` passes
 * (0 means no deadline). Returns false when it timed out.
 *
 * The value check is the caller's: a futex is only correct if the test and
 * the sleep happen without a window between them, and on one hart with
 * interrupts still off through the syscall that window does not exist. */
bool sched_futex_wait(virt_t addr, uint64_t deadline_ns);

/* The same for a USER futex: keyed by the caller's address space as well as
 * the address. Two processes running one non-PIE binary have their runtime
 * futexes at the same addresses; keyed by address alone, a wake in one
 * process woke a thread in the other, and the thread it was meant for slept
 * for ever. A vfork child shares its parent's address space and so its
 * futexes, as on Linux. */
bool sched_futex_wait_user(virt_t addr, uint64_t deadline_ns, uint32_t bits);

/* The same on an explicit key: (space, key) rather than the caller's address
 * space and address. For a shared futex in an area every process maps at
 * its own address (plan X1.4): space is the area, key its offset (+4, as no
 * futex lives at 0). space must not be 0 (the kernel's) or a page-table root. */
bool sched_futex_wait_keyed(uint64_t space, virt_t key, uint64_t deadline_ns, uint32_t bits);
uint32_t sched_futex_wake_keyed(uint64_t space, virt_t key, uint32_t count, uint32_t bits);

/* The key a thread waiting for descriptor readiness is blocked on.
 *
 * It must be wakeable, because a runtime **interrupts its own poller**: it
 * writes to an eventfd to say "stop waiting, something changed". A poller
 * that cannot be woken sleeps out the delay it was originally given, and the
 * runtime's timers are then as late as that delay — a correct-but-slow
 * kernel, which is the hard kind to diagnose because every individual sleep
 * is accurate.
 *
 * 1 rather than a real address: it shares the futex key space, and no user
 * futex lives at 1 because the lowest page is never mapped. */
#define SCHED_POLLER_KEY 1ull

/* ── kernel wait channels ───────────────────────────────────────────────────
 *
 * The same idea as a futex, keyed on a **kernel** pointer: a thread sleeps
 * on the address of whatever it is waiting for — a socket, a queue — and
 * whatever changes that thing wakes it.
 *
 * A separate key space from the futex addresses on purpose. A futex key is a
 * *user* address, and this kernel's user space reaches 256 GiB, which
 * includes every address a kernel pointer could have. Sharing one space
 * would let a program's futex alias a kernel object's wait channel, and a
 * spurious wake-up is the *good* outcome of that: the bad one is a wake
 * going to the wrong sleeper.
 *
 * `deadline_ns` of 0 waits with no deadline. Returns KERR_OK when woken,
 * KERR_TIMEDOUT when the deadline passed.
 */
int sched_wait_on(const void *chan, uint64_t deadline_ns);

/* **The same wait in three steps** (plan K4.2, stage 2b; core/waitmark.h): `sched_wait_begin(chan)`,
 * the caller's look at what it waits for, then `sched_wait_block(deadline_ns)` (answers as
 * `sched_wait_on`; at once and KERR_OK when a wake on the channel came since the begin) or, when
 * the look found there is nothing to wait for, `sched_wait_cancel()`. For a caller whose look is
 * not made under the lock the waker holds: no wake between the look and the sleep is lost. */
void sched_wait_begin(const void *chan);
int sched_wait_block(const void *chan, uint64_t deadline_ns);
void sched_wait_cancel(void);
uint32_t sched_wake_on(const void *chan, uint32_t max);

/* Sleeps until a deadline with nothing able to wake it early — the tick
 * ends it. For `nanosleep` and for an idle runtime's poller, both of which
 * would otherwise spin on the clock. False when there is no thread or no
 * deadline. */
bool sched_sleep_until(uint64_t deadline_ns);

/* `sched_sleep_until`'s sleeps woken by the tick: how many, then the sum and
 * worst (ns) of the tick's lateness past the deadline, then of the time from
 * that wake to running again. */
void sched_sleep_lateness(uint64_t out[5]);

/* How many sleeps there were, and how late the kernel woke them — the
 * average and the worst, in microseconds. The tick is the floor: a sleep
 * cannot end sooner than the next one. It is reported because "the sleep
 * took twenty times too long" has two possible causes, and this separates
 * them: a late wake-up is the kernel's, an on-time one means the program
 * never asked to sleep. */
void sched_sleep_report(uint64_t *count, uint64_t *average_late_us, uint64_t *worst_late_us);

/* Wakes up to `count` threads waiting on `addr`. Reports how many. */
uint32_t sched_futex_wake(virt_t addr, uint32_t count);

/* Wakes up to `count` threads waiting on the user futex `addr` in the
 * caller's own address space, of those whose wait has a bit in `bits`
 * (all ones for a plain wake). */
uint32_t sched_futex_wake_user(virt_t addr, uint32_t count, uint32_t bits);

/* **A wake that finds nobody, answered without the kernel lock** (K8.3).
 * A thread about to wait says so with `sched_futex_expect_user` before it
 * reads the futex word, and `sched_futex_expect_no_more` when its wait is
 * over, however it ended. `sched_futex_nobody_waits_user`, which takes no
 * lock, is then true only if no thread of the caller's address space is
 * between the two for `addr`: a wake there would wake none. */
void sched_futex_expect_user(virt_t addr);
/* The same for a futex keyed otherwise than by the caller's address space (`sched_futex_wait_keyed`):
 * the key is what is expected. */
void sched_futex_expect_keyed(uint64_t space, virt_t key);
void sched_futex_expect_no_more(void);
bool sched_futex_nobody_waits_user(virt_t addr);

/* Plan K4.2, stage 2e (the default; `minikern.wakeheld` turns it off): a private futex wake that finds somebody is made under
 * the scheduler's lock alone, from the trap handler's short way. `sched_futex_wake_user_free` answers
 * false when that is not on (or cannot be: no process), and the wake goes the long way. Only with the
 * scheduler's lock on; before any thread runs. */
void sched_wake_without_the_kernel_lock(bool on);
bool sched_futex_wake_user_free(virt_t addr, uint32_t count, uint32_t bits, uint32_t *woke);

/* Plan K4.2, stage 3, steps 1 and 2 (the default since 2026-12-29; `minikern.waitheld` turns it off): a private futex wait,
 * with a deadline (uptime nanoseconds) or none (0), sleeps under the scheduler's lock alone and its
 * thread, resumed, takes no kernel lock.
 * Called from the trap handler's short way after `sched_futex_expect_user` and the look at the word.
 * NOT: not this way (the option is off, or the thread is ended, freezing or holds something), and
 * nothing was done. WOKEN and TIMED_OUT: woken, or its deadline came, and nothing is wanted of the
 * thread on its way back: it returns to its program as it is. The other two have slept and must be
 * finished under the kernel lock, as the long way finishes: woken with something wanted (a signal, a
 * preemption, an end), or not woken (the caller tells a deadline that came, KERR_TIMEDOUT, from a
 * signal that ended the sleep, KERR_INTR). */
enum sched_free_wait {
    SCHED_FREE_WAIT_NOT,
    SCHED_FREE_WAIT_WOKEN,
    SCHED_FREE_WAIT_TIMED_OUT,
    SCHED_FREE_WAIT_WOKEN_AND_WANTED,
    SCHED_FREE_WAIT_NOT_WOKEN,
};
void sched_wait_without_the_kernel_lock(bool on);

/* **A timer tick taken from a program without the kernel lock** (plan K4.2,
 * stage 3; `minikern.freetick`, off while it is new). The tick's work is the
 * scheduler's and needs only its lock; what the way back to the program
 * would do under the kernel lock is looked at under the scheduler's lock, as
 * a futex wait made without the kernel lock looks at it.
 * NOT: not this way (the option is off, a beat's hook is due), nothing done.
 * DONE: the tick is served, the timer armed, and nothing is wanted of the
 * thread: it goes back to its program. FINISH: the tick is served and the
 * way back must be made under the kernel lock (a preemption, a signal, an
 * end, a freeze). */
enum sched_free_tick { SCHED_FREE_TICK_NOT, SCHED_FREE_TICK_DONE, SCHED_FREE_TICK_FINISH };
void sched_tick_without_the_kernel_lock(bool on);
enum sched_free_tick sched_tick_free(void);

/* A pre-emption without the kernel lock (`minikern.freepreempt`): a thread whose hart is the only thing
 * wanted of it gives the hart up under the scheduler's lock alone, from a free tick or a poke taken in
 * its program, and resumed takes no kernel lock. `sched_poke_free(false)` says whether a poke from a
 * program may go this way (NOT when the option is off) and does nothing; `(true)` serves it. */
void sched_preempt_without_the_kernel_lock(bool on);
uint64_t sched_preempts_without_the_kernel_lock(void);
enum sched_free_tick sched_poke_free(bool really);
enum sched_free_wait sched_futex_wait_user_free(virt_t addr, uint32_t bits, uint64_t deadline_ns);

/* Moves up to `count` waiters from the user futex `from` to `to` without
 * waking them (FUTEX_REQUEUE): a condition variable's broadcast hands its
 * waiters to the mutex one at a time instead of waking them all to fight
 * for it. Returns how many moved. */
uint32_t sched_futex_move_user(virt_t from, virt_t to, uint32_t count);

/* Where thread `tid`'s exit writes a 0 and wakes a waiter; 0 for nowhere.
 * `clone(CLONE_CHILD_CLEARTID)` and `set_tid_address` set it. */
void sched_set_clear_tid(uint64_t tid, virt_t addr);

/* The running thread's such address, which is then forgotten: its exit
 * uses it once, and an `execve` drops it, because it names memory of the
 * program that is gone. */
virt_t sched_take_clear_tid(void);

/* Ends the calling thread. Does not return. When it was the last one, the
 * process is over and this leaves through `uspace_exit`. */
void sched_exit_thread(int64_t status);

/* The calling thread's id, and how many threads are alive. */
/* A thread made runnable tells every idle and untimed hart (`on`, the default) or one idle hart
 * (`minikern.pokeone`); and how many tellings were of one, of all, and passed on by a hart leaving its idleness. */
void sched_poke_every_idle_hart(bool on);
void sched_poke_counts(uint64_t *one, uint64_t *all, uint64_t *passed_on);

/* An idle hart that wakes takes the kernel lock back before it looks for a thread (`on`: as it was, the
 * control `minikern.idleretake`) or does not (the default). */
void sched_idle_retakes_the_lock(bool on);

uint64_t sched_current_tid(void);
uint32_t sched_live_threads(void);

/* Threads of user processes that are running or waiting for a hart: what
 * the load average samples (Linux counts the same, plus D-state sleepers,
 * which this kernel does not distinguish). */
uint32_t sched_runnable_threads(void);

/* How many live threads one process has, which is what says whether *that*
 * process is finished. */
uint32_t sched_live_threads_of(const struct uproc *p);

/* How many slots one process still occupies in **any** state but free —
 * including `THREAD_DYING`, a thread that has ended but may still be on its
 * hart, running kernel code in the process's address space. A zombie can be
 * reaped (its address space destroyed) only when this is 0. */
uint32_t sched_threads_of(const struct uproc *p);

/* Called from the timer interrupt. Preempts the running thread when another
 * is runnable, and wakes anything whose futex deadline has passed. */
void sched_tick(void);

/* Turns on a line of log for every thread created, blocked, woken and
 * ended. It is verbose by design — a runtime's own view of what it asked
 * for, which is the only way to see why it is waiting for something that
 * will not happen — and off unless `minikern.trace=sched` is given. */
void sched_set_trace(bool on);
bool sched_tracing(void);

/* Whether the last tick asked for a preemption, cleared by asking.
 * Preemption happens on the way out of a trap, not inside the interrupt
 * handler — switching from inside one resumes the other thread with the
 * interrupt still unacknowledged. */
bool sched_take_preempt_request(void);

/* Frees every thread's kernel stack. Called when a process is torn down,
 * from a stack that is not one of them. */
void sched_shutdown(void);

/* Starts a kernel thread: fn(arg), in the kernel and nowhere else, with the
 * kernel lock held whenever it runs. It belongs to no process, so signals,
 * `exit_group` and the calls that name a thread by its id never reach it. It
 * waits with `sched_wait_on` and `sched_sleep_until` like any thread, and ends
 * by returning. First in, first out at real-time `priority` (1 to 99), or
 * fair with 0.
 *
 * May be called before init exists; it first runs when the harts schedule.
 * `name` is required and is what the debugger calls it. */
int sched_start_kernel_thread(const char *name, void (*fn)(void *), void *arg, uint32_t priority);

/* How many threads have been found to have overflowed their kernel stack.
 * Any value but zero means memory that belonged to something else was
 * written, and nothing after it can be trusted. */
uint32_t sched_stack_overflows(void);

/* How many times a thread could not be created because the table was full.
 * Any value but zero is a Go runtime about to abort. */
uint32_t sched_spawn_failures(void);
/* Threads an exit ended that left from a wait or were refused a resume
 * (`leave_if_told_to_end`): each is one race that used to hang the board. */
uint32_t sched_told_to_leave(void);
/* How often the next-deadline scan ran and the cycles it took (`/proc/klock`). */
/* How the scheduler finds the soonest sleeper's deadline: from a heap
 * (`core/deadlines.h`, plan K8.2), or by the walk it had before, which is the
 * control. Set once, before any thread sleeps. */
#define SCHED_DEADLINES_BY_SCAN 0u
#define SCHED_DEADLINES_BY_HEAP 1u
void sched_set_deadlines(uint32_t how);
uint32_t sched_deadlines(void);

void sched_deadline_scan_cost(uint64_t *scans, uint64_t *cycles);

/* How many times a thread saving its stack pointer found the slot no longer
 * its own — two harts with different ideas of what is running. */
uint32_t sched_slot_aliases(void);

/* How many ticks the scheduler has seen, and how many blocked threads it
 * has woken because their deadline passed. A deadline that never wakes is a
 * thread that waits for ever, and these two tell that apart from a tick
 * that never arrives. */
uint32_t sched_ticks_seen(void);

/* ── when this hart next needs the timer ───────────────────────────────── */

/* Works out what this hart is waiting for and arms — or **disarms** — its
 * timer accordingly.
 *
 * Called after every scheduling decision, because every one of them can
 * change the answer: a thread that blocks removes its slice, a thread that
 * wakes may add one, and a hart left with a single runnable thread and
 * nothing asleep needs no timer at all.
 *
 * Three things can want it:
 *
 *   - the running thread's **slice**, but only when something else is
 *     runnable; one thread alone is not competing with anybody and a timer
 *     that interrupts it would be pure overhead;
 *   - the soonest **deadline** any blocked thread is waiting for;
 *   - **housekeeping**, which only hart 1 does.
 *
 * `timer_arm_at` ignores a request for a deadline it already holds, so
 * calling this often is cheap; what is not cheap is the firmware call it
 * skips.
 */
/* Turns dynamic ticks on: the scheduler arms a one-shot timer for the next
 * thing that is actually due, instead of a periodic clock. Off by default —
 * see `sched_run` and docs/PREEMPTION_MODEL.md. */
void sched_set_dynticks(bool on);

void sched_arm_timer(void);

/* How many times an idle hart's backstop timer found work that should have
 * woken it. Any value but zero is a lost wakeup: the machine kept going
 * because of a timeout rather than because the scheduler was right. */
uint32_t sched_missed_pokes(void);

/* How many times a hart stopped looking for work while the soonest deadline
 * in the system was armed on no hart at all. **Every one of these is a hang
 * that did not happen yet**: nothing will interrupt any hart, so whoever was
 * waiting waits for ever. It must be zero. */
uint32_t sched_lost_deadlines(void);

/* Deadlines armed after their moment had passed: how many, how many were
 * followed by a timer interrupt on that hart, the worst lateness at arming
 * and the worst wait for the interrupt after it. */
struct sched_past_arm_report {
    uint64_t arms;
    uint64_t fired;
    uint64_t worst_behind_us;
    uint64_t worst_fire_us;
    uint64_t superseded;
    uint64_t worst_behind_by_source_us[3]; /* slice, beat, sleeper */
};
void sched_past_arms(struct sched_past_arm_report *out);

/* Threads that could not be resumed because their saved stack pointer was
 * not inside their own kernel stack. A thread cannot do this to itself:
 * any value but zero is the kernel having lost track of whose stack is
 * whose, and it is the one way a *kernel* register set becomes a user
 * frame. */
uint32_t sched_bad_resumes(void);

/* Keeps every thread on the hart it first ran on. A diagnostic for §0's
 * race: it leaves four harts running user code while no thread's state ever
 * passes between them. */
void sched_pin_threads(bool on);

/* The way back to a program (plan K4.2 stage 1): whether the scheduler has nothing to do on it for the
 * running thread; every return goes the whole way unless `minikern.plainreturn` is given (it is new,
 * and not yet trusted); and how many returns went each way. */
bool sched_return_is_plain(void);
void sched_every_return_in_full(bool on);
void sched_return_counts(uint64_t *plain, uint64_t *full);

/* /proc/schedlock (plan K4.2, stage 2a): how many changes of the run state came from an entry that
 * marks itself as the scheduler's and how many from none, with the callers of those. */
uint32_t sched_lock_report(char *out, uint32_t room);

/* Whether this hart holds the scheduler's lock: what the kernel lock's order check asks. */
bool sched_holds_its_lock(void);

/* `minikern.runqueues=4`: a queue of fair threads a hart instead of one queue for all (Matt,
 * 2026-12-28: per-core queues with selective stealing, domains, and push and pull balancing): a woken
 * thread is pushed to a hart with nothing to run, its last one first, and takes its hart from a thread
 * well ahead of it; a hart with an empty queue pulls from the longest; nothing is balanced by a timer; and the counts that
 * tell the two apart: threads resumed, those resumed on another hart than they last ran on, and those
 * a hart took from another's queue. */
struct sched_queue_counts {
    uint32_t queues;
    uint64_t resumes, migrations, steals;
    uint64_t pushes;        /* woken threads sent to another hart than their last, to run sooner */
    uint64_t wake_preempts; /* harts asked to give way to a thread woken into their queue */
};
void sched_set_run_queues(uint32_t queues);
void sched_queue_counts(struct sched_queue_counts *out);

/* `minikern.schedscan`: the pick of a thread, the least virtual clock and the wakes walk every slot of
 * the thread table, as before 2026-12-28, instead of the sets of the runnable and the blocked. The
 * control for plan K4.2's stage 0. */
void sched_walk_every_slot(bool on);

/* A process's nice value: its first live thread's (all start equal). */
int32_t sched_nice_of(const struct uproc *proc);

/* **Affinity**: which harts may run the calling thread, as a bitmask of
 * indices into the hart table — not of hart ids, which are the firmware's
 * and start at 1 on this board. Inherited at `clone`.
 *
 * Setting is refused when the mask leaves nowhere to run, rather than
 * accepted into a thread that will never be chosen again. */
uint64_t sched_affinity(void);
bool sched_set_affinity(uint64_t mask);

/* The same for any thread by id, 0 being the caller: false when there is no
 * such thread (or, for the second, nowhere left for it to run). */
bool sched_affinity_of(uint64_t tid, uint64_t *mask);
bool sched_set_affinity_of(uint64_t tid, uint64_t mask);

/* The next id for a thread or a process, and a fresh start for a machine
 * with no process left. */
uint64_t sched_new_id(void);
void sched_restart_ids(void);

/* After `execve`: the calling thread is the process's first, whatever it
 * was, so its id is the pid and its name is the program's. */
void sched_become_first_thread(void);

/* The calling thread's name: its creator's until it, or an `execve`, changes it. */
const char *sched_thread_name(void);
void sched_set_thread_name(const char *name);

/* Any thread's, by id ("" when there is none), and setting it: false when
 * there is no such thread. */
const char *sched_name_of(uint64_t tid);
bool sched_set_name_of(uint64_t tid, const char *name);

/* A thread as the debugger shows it. `user` is the frame it last entered the
 * kernel with; deadline 0 is none. Read with every other hart stopped, or
 * under the kernel lock. False for an unused slot. */
struct trapframe;
struct sched_thread_info {
    uint64_t tid;
    uint32_t pid;
    uint32_t hart; /* where it runs or last ran */
    const char *name;
    const char *state;
    bool running; /* on `hart`, now */
    int32_t nice;
    uint32_t rt_priority; /* 0: the fair class */
    uint64_t vruntime;    /* the fair class's clock: who is least runs next */
    uint64_t cpu_ns;
    uint64_t deadline_ns;
    uint64_t ksp;
    uint64_t resumes_at; /* where in the kernel, for one that is not running */
    uint64_t resumes_fp; /* and its frame pointer there */
    uint64_t waits_on;
    const struct trapframe *user;
};
bool sched_describe_slot(uint32_t slot, struct sched_thread_info *out);

/* The debugger let the machine go on: deadlines that passed while it was held
 * are not the scheduler's lateness. */
void sched_machine_went_on(uint64_t now);

/* A process's `index`th live thread's id, 0 past the last. */
uint64_t sched_thread_of(const struct uproc *p, uint32_t index);

/* **Isolation**: harts the scheduler places no work on at all, so that
 * something else can have them. A property of the machine's configuration,
 * set once from the command line (`minikern.isolate=<mask>`), where
 * affinity is a property of a thread. An isolated hart still idles inside
 * the scheduler, so it can be given work again without being restarted. */
/* The round-robin quantum, for `SCHED_RR` only. 10 ms, which is long
 * against the 1.5 ms fair floor on purpose: a real-time thread is not
 * sharing, it is taking turns with its own equals. */
#define SCHED_RR_QUANTUM_NS 10000000ull

/* The real-time priority range. 0 is the fair class; 1..99 are real-time,
 * higher first — the range POSIX and Linux both use, so a program that asks
 * `sched_get_priority_max` gets the answer it expects. */
#define SCHED_RT_PRIORITY_MAX 99u

/* The real-time class: priority 0 is the fair class, 1..99 real-time.
 * Inherited at `clone`, like nice and affinity. Setting it yields, because
 * a thread that has just raised itself above the one it shares a hart with
 * should be the one running. */
/* **Stops and resumes every thread of a process.** `SIGSTOP` and `SIGCONT`
 * act on the process rather than being delivered to a handler, so they are
 * the scheduler's to implement. A thread running on another hart stops at
 * its next return to user mode. Returns how many threads moved, so "stopped
 * a process" can be told from "there was nothing to stop". */
uint32_t sched_stop_process(uint32_t pid);

/* **The freezer** (plan S1.3): every program's thread is asked to pause at
 * its next return to user mode, where it holds nothing — invisibly to its
 * parent (no SIGCHLD, no `wait` report), and neither SIGCONT nor a wake ends
 * the pause; SIGKILL does. Hibernation freezes everything before syncing;
 * the display will pause its own programs when unplugged (E2.13).
 *
 *   sched_freeze_all       asks; returns at once
 *   sched_first_unfrozen   a thread asked that is not yet frozen enough
 *                          (paused, stopped, or asleep holding nothing), 0
 *                          when none: poll it, with a deadline
 *   sched_thaw_all         lets them all go; a SIGSTOP that came while one
 *                          was frozen stops it now
 *   sched_freeze_if_asked  from the return to user mode (`on_user_return`)
 *
 * Kernel threads are never frozen. */
/* **Parking the other harts** (hibernation): `sched_park_other_harts` asks
 * every hart but this one to stop in the firmware (SBI HSM) at the top of its
 * scheduling loop, where it runs no thread, holding nothing;
 * `sched_harts_not_parked` counts those not there yet — poll it, with a
 * deadline. `sched_stop_parking` ends the request and answers which hart
 * indices are stopped, for the board to start again; a hart started again
 * calls `sched_hart_unparked`. */
void sched_park_other_harts(void);
uint32_t sched_harts_not_parked(void);
uint64_t sched_stop_parking(void);
void sched_hart_unparked(void);

void sched_freeze_all(void);
void sched_thaw_all(void);
uint64_t sched_first_unfrozen(void);
void sched_freeze_if_asked(void);
void sched_freezer_counts(uint64_t *freezes, uint64_t *thaws);

/* One process's threads paused the same way, for a reason of their own
 * (E2.13, the display's unplug): `sched_thaw_all` does not let them go and
 * `sched_thaw_process` lets go of nothing else. Invisible to the parent as
 * above. A thread the process makes meanwhile pauses too. Each returns
 * how many threads it asked or let go. */
uint32_t sched_freeze_process(uint32_t pid);
uint32_t sched_thaw_process(uint32_t pid);

/* Raises a signal on a process — meaning on the thread of it that will
 * notice first. This kernel has no process-wide pending set, so "the
 * process" is approximated by its first live thread: right for the signals
 * a shell sends, and not right for a multi-threaded program catching them.
 * Returns false if the process has no thread to raise it on. */
bool sched_raise_on_process(uint32_t pid, uint32_t signo, struct sig_origin from);

/* Whether the running thread has an unblocked signal waiting.
 *
 * A blocking read needs it: a read interrupted by a signal has to return so
 * the handler can run, and a read that keeps waiting makes `^C` do nothing
 * until the user types a line — which looks exactly like the key being
 * ignored. */
bool sched_signal_pending(void);
uint32_t sched_continue_process(uint32_t pid);

/* The policies, by Linux's numbers. */
#define SCHED_OTHER 0
#define SCHED_FIFO 1
#define SCHED_RR 2
#define SCHED_BATCH 3
#define SCHED_IDLE 5
/* With a policy in `sched_setscheduler`: what the thread makes is not given its class. */
#define SCHED_RESET_ON_FORK 0x40000000

/* All that says how a thread is scheduled. */
struct sched_policy {
    int32_t policy;
    int32_t nice;
    uint32_t rt_priority; /* 0 unless the policy is a real-time one */
    /* SCHED_RESET_ON_FORK: what this thread makes starts in the fair class.
     * A display server asks for it, so that what it launches does not run
     * ahead of everything as it does. */
    bool not_inherited;
};

/* A thread's, by id, 0 being the caller; false when there is no such one.
 * Setting one's own may give the hart up at once. */
bool sched_policy_of(uint64_t tid, struct sched_policy *out);
bool sched_set_policy_of(uint64_t tid, const struct sched_policy *want);

void sched_set_isolated(uint64_t mask);

/* Whether the tick may take a hart from a thread that has not yielded.
 * Off means threads switch only at points they chose, which separates what
 * a context switch saves from when one is allowed to happen. */
void sched_set_preemption(bool on);

/* How long a slice is, in nanoseconds. One value for now: the fair class
 * in Phase 2 computes it per thread from the runnable count and weights. */
/* The floor on a slice: below this, switching costs more than the slice
 * delivers. 1.5 ms, which Phase 0 settled by measurement — an
 * address-space switch on this machine costs about 330 ns more than a
 * thread switch (no ASID, so the TLB is flushed), which is 0.02% of this,
 * so the plan's fallback of widening the quantum was not needed.
 * `docs/scheduler-phase0.md` has the table. */
#define SCHED_SLICE_NS 1500000ull

/* The period in which every runnable thread should get a turn. A thread's
 * slice is its share of this by weight, floored at `SCHED_SLICE_NS` — so
 * eight runnable threads of equal weight get 1.5 ms each and the period
 * stretches to 12 ms rather than the slices shrinking to nothing. */
#define SCHED_TARGET_LATENCY_NS 12000000ull

/* What waking is worth, as a credit against the smallest virtual clock.
 * Half the target period: enough that a thread which has just been woken is
 * served before threads that have been running, and bounded so that
 * sleeping repeatedly does not accumulate a claim. */
#define SCHED_WAKE_CREDIT_NS 6000000ull
uint32_t sched_deadline_wakes(void);

/* How often the kept counts of runnable threads differed from the table:
 * 0 unless a state was changed past the one place that keeps them. */
uint64_t sched_count_drifts(void);

#endif
