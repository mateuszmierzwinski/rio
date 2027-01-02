/* trap — exceptions and interrupts, of which RISC-V has one entry point.
 *
 * This is where the architecture pays off most visibly. The ARM kernel this
 * migrated from needed **eight** vectors, each a branch into mode-specific
 * code, with registers banked per mode so that reading the interrupted
 * context meant knowing which mode you came from — and a trap from user mode
 * landed on a different stack from a trap in the kernel.
 *
 * Here there is one `stvec`, and the cause is a number in `scause`. The
 * frame is saved on the stack that was in use, the handler decides from the
 * cause, and `sret` returns. One path, one frame layout, one place to look.
 *
 * `scause`'s top bit distinguishes an interrupt from an exception, and the
 * rest is the code. `sepc` is where it happened and `stval` is the address or
 * instruction that caused it — which is what makes a fault report useful
 * rather than merely alarming.
 */
#ifndef MINIKERN_ARCH_RISCV_TRAP_H
#define MINIKERN_ARCH_RISCV_TRAP_H

#include <stdbool.h>
#include <stdint.h>

/* The interrupted context, as the entry code saves it. The register order is
 * x1..x31 so that a dump can be printed by index, with the CSRs after. */
struct trapframe {
    uint64_t x[32];   /* x[0] is unused: x0 is the zero register */
    uint64_t sepc;    /* where the trap happened, and where sret returns */
    uint64_t sstatus;
    uint64_t scause;
    uint64_t stval;
    uint64_t kernel_tp;  /* the hart id to restore on a trap from user mode */
    /* Non-zero when the entry code took its **user** path, which it decides
     * by `sscratch` being armed. `sstatus.SPP` is the hardware's answer to
     * the same question, and `trap_mismatched_entries` counts the times
     * they disagree — see `frame.h`. It was the frame's alignment padding. */
    uint64_t entry;
};

/* Exception causes this kernel names. The rest are printed by number. */
#define SCAUSE_INTERRUPT (1ull << 63)
#define EXC_INSN_MISALIGNED 0u
#define EXC_INSN_FAULT 1u
#define EXC_ILLEGAL_INSN 2u
#define EXC_BREAKPOINT 3u
#define EXC_LOAD_MISALIGNED 4u
#define EXC_LOAD_FAULT 5u
#define EXC_STORE_MISALIGNED 6u
#define EXC_STORE_FAULT 7u
#define EXC_ECALL_FROM_U 8u
#define EXC_ECALL_FROM_S 9u
#define EXC_INSN_PAGE_FAULT 12u
#define EXC_LOAD_PAGE_FAULT 13u
#define EXC_STORE_PAGE_FAULT 15u

/* Interrupt causes, which are the same numbers with the top bit set. */
#define IRQ_S_SOFTWARE 1u
#define IRQ_S_TIMER 5u
#define IRQ_S_EXTERNAL 9u

/* Points this hart's `stvec` at the entry code. Per hart, because `stvec` is
 * per hart — the ARM project learned that lesson the hard way, when a core
 * that skipped its own vector-table write sent its first exception to
 * address zero. */
void trap_init_cpu(void);

/* What a cause code means, for a report. Never NULL. */
const char *trap_cause_name(uint64_t scause);

/* Prints the frame: the cause, where it happened, the faulting address and
 * every register. The ARM project's equivalent is what made each of its
 * bring-up faults diagnosable instead of a silent hang. */
void trap_dump(const struct trapframe *tf);

/* Called after a panic has been printed: the debugger, which does not return. */
void trap_set_panic_hook(void (*hook)(const struct trapframe *tf));

/* Called from the entry code with the saved frame. Exported because the
 * assembly calls it; not meant for anyone else. */
void trap_handle(struct trapframe *tf);

/* For a hart waiting for the kernel lock with interrupts off: serves an
 * external interrupt pending in its own context, when that context carries
 * only sources routed everywhere, which are lockless by construction
 * (`plic_route_everywhere`). Not on the boot hart, whose context also holds
 * sources that need the lock. */
void trap_serve_lockless_while_waiting(void);

/* Lets interrupts reach the kernel at all (`sstatus.SIE`). Separate from
 * enabling any particular source, so the kernel decides when it is ready to
 * be interrupted rather than discovering it was not. */
void trap_enable_interrupts(void);

/* Sleeps until an interrupt is pending, then takes it, and returns with
 * interrupts off as they were.
 *
 * **`wfi` runs with interrupts OFF.** The old idiom — enable, `wfi`,
 * disable — loses a wake: an interrupt already pending is taken at the
 * enable, BEFORE the `wfi`, and the trap returns to the `wfi` with nothing
 * left to wake it. For the timer that was fatal, because the handler
 * disarms the comparator: the hart then slept with no timer at all until a
 * stray device interrupt, and a 1 ms sleeper woke up to five seconds late.
 * A pending interrupt that is enabled in `sie` ends `wfi` whatever
 * `sstatus.SIE` says, so this cannot sleep through one. */
void trap_wait_for_interrupt(void);

/* A short call (`trap_set_fast_call`) that has answered but needs the way back made under the kernel
 * lock asks with `trap_finish_under_the_lock` before it returns true; `finish`, when set, is then run
 * first under the lock, with the frame. */
void trap_set_fast_finish(void (*finish)(struct trapframe *tf));

/* Who serves a timer tick taken in a program without the kernel lock: 0 not
 * this way (nothing done), 1 served and the program goes on, 2 served and
 * the way back is made under the lock. */
void trap_set_free_tick(int (*tick)(void));

/* Where a system call's cycles go: counting on or off for the call numbered `call`, the sums between the
 * marks along its way, and what one read of the time costs in cycles. */
void trap_cost(bool on, uint64_t call);
/* A finer point inside the measured call, from any module on its way (numbers below 32): off, one load. */
void trap_cost_point(uint32_t point);
void trap_cost_points(uint64_t sums[32]);
void trap_every_entry(uint64_t out[2][16]);
void trap_cost_read(uint64_t sums[11], uint64_t *calls);
uint64_t trap_cost_of_a_time_read(void);
uint64_t trap_ticks_of_a_thousand_cycle_reads(void);
uint64_t trap_ticks_of_a_thousand_additions(void);

/* Where each timer interrupt found the hart goes to `take` (a sampling profiler); NULL for nobody. */
void trap_set_sampler(void (*take)(uint64_t pc, bool from_user));

/* A poke (software interrupt) taken in a program offered to `poke` before the kernel lock is taken:
 * `poke(false)` answers 0 when it will not serve pokes and does nothing; `poke(true)` serves one and
 * answers as a free tick does (1: the program goes on; 2: finish the way back under the lock). */
void trap_set_free_poke(int (*poke)(bool really));
void trap_finish_under_the_lock(void);

/* Pokes (software interrupts) taken in kernel mode and answered without the kernel lock. */
uint64_t trap_pokes_without_the_lock(void);
void trap_disable_interrupts(void);

/* Installs a handler for faults the kernel is **expecting** — a self-test
 * taking a deliberate exception. It returns true when it has dealt with the
 * frame (typically by advancing `sepc` past the instruction), and the trap
 * returns; false means the fault was not the expected one and the kernel
 * reports it and stops. NULL clears it. */
/* **It is the one handler of every exception**, the system calls of a running
 * program included. A probe that borrows it while programs run must pass on
 * what is not its own to the handler this returns, and put that back. */
typedef bool (*trap_handler_fn)(struct trapframe *tf);
trap_handler_fn trap_set_expected(trap_handler_fn handler);

/* The kernel lock, as a port: taken on entering the kernel and released on
 * leaving it. A port rather than a direct call because `arch/` may not
 * include `kernel/` — a trap vector that knew about the scheduler's lock
 * would be the first inward-pointing dependency in the tree. `enter`
 * reports whether it took the lock; `exit` is given that answer back. */
void trap_set_lock(bool (*enter)(void), void (*exit)(bool));

/* Names who may answer a program's system call before the kernel lock is
 * taken. It is asked for every call from user mode with no lock held; true
 * means it wrote the result into the frame and stepped past the `ecall`,
 * false that the call goes the usual way, untouched. */
void trap_set_fast_call(bool (*call)(struct trapframe *tf));

/* A page fault from a program offered to `fault` before the kernel lock is
 * taken (plan K4.3, step 4b): true when it served it and the program goes on. */
void trap_set_fast_fault(bool (*fault)(struct trapframe *tf));

/* Names who is told the time since boot whenever a hart goes back to a
 * program: called with no lock, from every hart. */
void trap_set_time_sink(void (*sink)(uint64_t now_ns));

/* Stores two words at a user address without the lock that keeps the
 * address mapped: 0 when stored, 1 when the store faulted (nothing is
 * promised about the first word then). The caller checks that the range is
 * the program's (below the kernel) and aligned. */
int trap_store_user_pair(uint64_t at, uint64_t first, uint64_t second);
/* The same guard for reading one 32-bit word of the program's (a futex
 * word): 0 with *out set, 1 when the address did not hold still. */
int trap_load_user_word(uint64_t at, uint32_t *out);

/* How many calls were answered without the lock, and how many guarded
 * stores faulted and sent their call the slow way. */
void trap_fast_call_counts(uint64_t *answered, uint64_t *stores_refused);

/* Where the trap path reports what it is doing while the kernel lock is held,
 * so that the longest hold can be attributed to a kind of trap. Optional: a
 * kernel with no tag port measures the same times and cannot name them. */
void trap_set_lock_tag(void (*tag)(uint64_t));

/* A hook run on the way back to user mode, after a trap that came from
 * there has been handled. This is where a preemption belongs: inside the
 * interrupt handler the controller has not been told the interrupt is
 * finished, so a thread switch from there resumes the other thread with the
 * interrupt still pending. NULL to remove it. */
void trap_set_user_return_hook(void (*hook)(struct trapframe *tf));

/* Traps that entered by the user path while the hardware said they came
 * from the kernel — `sscratch` armed with the kernel still running. Any
 * value but zero means a trap frame was written over a stack that was in
 * use, which is how a kernel register set reaches user mode. */
uint64_t trap_mismatched_entries(void);

/* The most harts that have been inside the kernel at the same time. One, by
 * construction — the kernel lock is what makes four harts safe without
 * auditing every structure here — and every argument that ends "but the lock
 * prevents that" rests on it. */
uint32_t trap_most_harts_inside(void);

/* How long a hart (by enumeration index) has spent in user mode: from each
 * return to user mode to the trap that next brought it back. */
uint64_t trap_user_ns(uint32_t index);

/* Traps taken since boot by cause: `interrupt` picks the half of `scause`,
 * `code` the cause within it (0 for a code past TRAP_CAUSES). */
#define TRAP_CAUSES 16u
uint64_t trap_cause_count(bool interrupt, uint32_t code);

/* Who is told how long each stretch in user mode lasted, on the hart that
 * ran it, as it ends — before the kernel lock is taken. NULL for nobody. */
void trap_set_user_time_sink(void (*sink)(uint64_t ns));

/* Marks the calling hart as entering user mode now — for the one way into
 * user mode that is not a return from a trap, a thread's first start. */
void trap_note_entering_user(void);

/* How many software interrupts (cross-hart pokes) this machine has actually
 * taken as traps, which is not the same as how many were sent. */
uint64_t trap_software_interrupts(void);

/* Prints what the hart at `index` last trapped on, and whether it got the
 * kernel lock: for a hart that will not answer. */
void trap_report_hart(uint32_t index);
/* The same record as numbers — scause, sepc, stval of the hart's last trap —
 * for a report that cannot call `kprintf` (the kernel lock's stuck report). */
void trap_last(uint32_t index, uint64_t out[3]);

#endif
