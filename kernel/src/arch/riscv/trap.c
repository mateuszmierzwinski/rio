#include "arch/riscv/trap.h"
#include "kernel/entropy.h"

#include "arch/riscv/frame.h"
#include "arch/riscv/plic.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "kernel/irq.h"

/* Set by the composition root: names what this hart does under the lock. */
static void (*lock_tag)(uint64_t);

/* The frame the entry code writes and the structure the C reads are two
 * descriptions of one thing, so they are checked against each other here
 * rather than trusted to stay in step. */
_Static_assert(sizeof(struct trapframe) == FRAME_SIZE, "trapframe and frame.h disagree");
_Static_assert(__builtin_offsetof(struct trapframe, sepc) == FRAME_SEPC, "sepc offset");
_Static_assert(__builtin_offsetof(struct trapframe, sstatus) == FRAME_SSTATUS, "sstatus offset");
_Static_assert(__builtin_offsetof(struct trapframe, scause) == FRAME_SCAUSE, "scause offset");
_Static_assert(__builtin_offsetof(struct trapframe, stval) == FRAME_STVAL, "stval offset");
_Static_assert(__builtin_offsetof(struct trapframe, kernel_tp) == FRAME_KTP, "kernel_tp offset");
_Static_assert(__builtin_offsetof(struct trapframe, entry) == FRAME_ENTRY, "entry offset");
_Static_assert(__builtin_offsetof(struct trapframe, kernel_tp) == FRAME_KTP, "kernel_tp offset");
_Static_assert(FRAME_SIZE % 16u == 0u, "a stack pointer must stay 16-byte aligned");

void trap_entry(void);

/* The ABI's names, so a dump reads like the code that faulted rather than
 * like a table of x-numbers. */
static const char *const reg_names[32] = {
    "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",
    "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5",
    "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6",
};

static const char *exception_name(uint64_t code) {
    switch (code) {
        case EXC_INSN_MISALIGNED: return "instruction address misaligned";
        case EXC_INSN_FAULT: return "instruction access fault";
        case EXC_ILLEGAL_INSN: return "illegal instruction";
        case EXC_BREAKPOINT: return "breakpoint";
        case EXC_LOAD_MISALIGNED: return "load address misaligned";
        case EXC_LOAD_FAULT: return "load access fault";
        case EXC_STORE_MISALIGNED: return "store address misaligned";
        case EXC_STORE_FAULT: return "store access fault";
        case EXC_ECALL_FROM_U: return "ecall from user mode";
        case EXC_ECALL_FROM_S: return "ecall from supervisor mode";
        case EXC_INSN_PAGE_FAULT: return "instruction page fault";
        case EXC_LOAD_PAGE_FAULT: return "load page fault";
        case EXC_STORE_PAGE_FAULT: return "store page fault";
        default: return "unknown exception";
    }
}

static const char *interrupt_name(uint64_t code) {
    switch (code) {
        case IRQ_S_SOFTWARE: return "software interrupt";
        case IRQ_S_TIMER: return "timer interrupt";
        case IRQ_S_EXTERNAL: return "external interrupt";
        default: return "unknown interrupt";
    }
}

const char *trap_cause_name(uint64_t scause) {
    uint64_t code = scause & ~SCAUSE_INTERRUPT;
    return (scause & SCAUSE_INTERRUPT) != 0 ? interrupt_name(code) : exception_name(code);
}

/* Four registers per line, named. Reading a fault report should not require
 * counting columns. */
static void dump_registers(const struct trapframe *tf) {
    for (uint32_t i = 1; i < 32u; i++) {
        kprintf("%-5s %016llx%s", reg_names[i], (unsigned long long)tf->x[i],
                (i % 4u) == 0 ? "\n" : "  ");
    }
    kprintf("\n");
}

void trap_dump(const struct trapframe *tf) {
    kprintf("trap: %s (scause %016llx)\n", trap_cause_name(tf->scause),
            (unsigned long long)tf->scause);
    kprintf("trap: sepc %016llx  stval %016llx  sstatus %016llx\n",
            (unsigned long long)tf->sepc, (unsigned long long)tf->stval,
            (unsigned long long)tf->sstatus);
    dump_registers(tf);
}

/* What the kernel does with a fault it did not expect, which for now is to
 * report it fully and stop. Resuming would be guessing, and a kernel that
 * guesses after a store fault corrupts whatever it guesses about. */
static void (*panic_hook)(const struct trapframe *tf);

void trap_set_panic_hook(void (*hook)(const struct trapframe *tf)) {
    panic_hook = hook;
}

static void unexpected(struct trapframe *tf) {
    kprintf("\nPANIC: unhandled trap in the kernel\n");
    if (panic_hook != NULL) {
        panic_hook(tf);
    } else {
        trap_dump(tf);
    }
    for (;;) {
        __asm__ volatile("wfi");
    }
}

/* A handler the self-tests install to step over the instruction that
 * faulted, so a deliberate fault can be taken and survived. */
static bool (*expected_handler)(struct trapframe *tf);

trap_handler_fn trap_set_expected(trap_handler_fn handler) {
    trap_handler_fn before = expected_handler;
    expected_handler = handler;
    return before;
}

/* An interrupt, which is a normal event and not a fault: the timer ticks,
 * or a device wants attention. Unlike an exception, `sepc` is left alone —
 * the interrupted instruction has not run yet. */
/* How many software interrupts have actually been **taken**, as against
 * sent. The two are not the same thing and the difference is invisible
 * without counting: a poke to an idle hart ends its `wfi` whether or not
 * the interrupt is enabled, so the whole poking mechanism appears to work
 * while no hart ever traps on one — and then a poke whose purpose is to
 * interrupt a *busy* hart does nothing at all. */
static uint64_t software_interrupts;

uint64_t trap_software_interrupts(void) {
    return software_interrupts;
}

/* An external interrupt claimed before the lock was taken
 * (`claim_an_external`), served under it. */
static void serve_external(uint32_t irq) {
    if (irq == 0) {
        return;
    }
    /* Which source, in the lock's record: "an external interrupt" held the
     * lock 8 ms and named no device. Bits 32+ of the tag. */
    if (lock_tag != NULL) {
        lock_tag(((uint64_t)1u << 63) | IRQ_S_EXTERNAL | ((uint64_t)irq << 32));
    }
    irq_dispatch(irq);
    plic_complete(irq);
    irq_completed(irq);
}

static bool handle_interrupt(uint64_t code, uint32_t claimed) {
    /* **Every interrupt feeds the entropy pool.**
     *
     * `entropy_add_timing` had no callers at all, so the pool stayed zero,
     * `entropy_fill` reported itself unseeded, and `random_fill` hashed the
     * same zeroed pool on every boot — which made address randomisation
     * produce *identical* addresses in two consecutive runs. A complete,
     * well-written mechanism that nothing ever fed.
     *
     * The cycle counter's low bits are the sample. What makes them vary is
     * that the interrupted work does: a timer tick lands at a slightly
     * different point in whatever the hart was doing, and on real hardware
     * that spread is real. Under emulation it is much smaller, which is why
     * the ARM project this came from ended up here too.
     *
     * In the trap path, so it must stay cheap: a read of a counter and an
     * exclusive-or. The hashing happens when the pool is read. */
    {
        uint64_t now;
        __asm__ volatile("rdcycle %0" : "=r"(now));
        entropy_add_timing((uint32_t)now);
    }
    switch (code) {
    case IRQ_S_TIMER:
        timer_on_tick();
        return true;
    case IRQ_S_EXTERNAL:
        serve_external(claimed);
        return true;
    case IRQ_S_SOFTWARE:
        software_interrupts++;
        /* Clearing it is the whole handler. A hart is poked because the
         * answer to "what should I be running?" has changed — work has
         * appeared, or what it is running should stop — and that question
         * is asked on the way out of every trap anyway. The interrupt's job
         * is only to end the `wfi`. */
        __asm__ volatile("csrc sip, %0" : : "r"(2ull));
        return true;
    default:
        return false;
    }
}

/* Traps whose two answers to "where did this come from?" disagreed. */
static uint64_t mismatched_entries;

uint64_t trap_mismatched_entries(void) {
    return mismatched_entries;
}

/* **The two sources of truth, compared.**
 *
 * The entry code decides "this came from user mode" from `sscratch` being
 * armed; the hardware records it in `sstatus.SPP`. They agree unless
 * `sscratch` is armed while the kernel is still running — which is a window
 * the kernel opens itself, and in that window a trap writes its frame onto
 * a stack that is in use. The consequence was a thread entering user mode
 * with a kernel program counter, found as an endless instruction page fault
 * inside `uspace_enter_frame`.
 *
 * It is checked rather than reasoned about because the window was closed by
 * argument once already: the comment in `trap_entry.S` said `sscratch` is
 * "zero while the kernel runs", and it was not. */
static void check_the_entry_agrees(const struct trapframe *tf) {
    bool by_user_path = tf->entry != 0;
    bool from_user = (tf->sstatus & (1ull << 8)) == 0;
    if (by_user_path == from_user) {
        return;
    }
    if (mismatched_entries++ == 0) {
        kprintf("\ntrap: **this trap entered by the %s path but came from %s** —"
                " sepc %016llx sp %016llx\n",
                by_user_path ? "user" : "kernel", from_user ? "user mode" : "the kernel",
                (unsigned long long)tf->sepc, (unsigned long long)tf->x[2]);
    }
}

static void (*user_return_hook)(struct trapframe *tf);

void trap_set_user_return_hook(void (*hook)(struct trapframe *tf)) {
    user_return_hook = hook;
}

/* Whether this trap came from user mode, which `sstatus.SPP` records: 0 for
 * user, 1 for supervisor. It is the saved value in the frame and not the
 * live register, because the handler itself is running in supervisor mode
 * and the live bit would say so. */
static bool came_from_user(const struct trapframe *tf) {
    return (tf->sstatus & (1ull << 8)) == 0;
}

/* Runs whatever must happen on the way back to user mode — which is where a
 * preemption belongs. Switching threads from **inside** the interrupt
 * handler would resume the other thread with the interrupt not yet
 * acknowledged at the controller, so the tick records the request and it is
 * acted on here. */
static void on_the_way_back(struct trapframe *tf) {
    if (user_return_hook != NULL && came_from_user(tf)) {
        if (lock_tag != NULL) {
            lock_tag(0x2020u); /* breadcrumb: the return to user (signals, preemption) */
        }
        user_return_hook(tf);
    }
}


void trap_set_lock_tag(void (*tag)(uint64_t)) {
    lock_tag = tag;
}

/* Every trap, holding the kernel lock for as long as it is in the kernel.
 *
 * Taking it here and releasing it on the way out is what makes four harts
 * safe without auditing every structure: one hart is inside the kernel at a
 * time, and the parallelism is in user space. `klock_enter` reports whether
 * it actually took the lock, because a hart may already hold it — an idle
 * hart takes an interrupt with the lock released and re-acquires it, and a
 * thread resumed by the scheduler holds what the scheduler held.
 *
 * The lock is a port rather than a direct dependency: `arch/` must not
 * include `kernel/`, and a trap vector that knew about the scheduler's lock
 * would be the first inward-pointing dependency in the tree.
 */
static bool (*lock_enter)(void);
static void (*lock_exit)(bool);

void trap_set_lock(bool (*enter)(void), void (*exit)(bool)) {
    lock_enter = enter;
    lock_exit = exit;
}


/* How many harts have been inside the kernel at the same time, and the most
 * there has ever been.
 *
 * One, by construction: `klock_enter` on the way in and `klock_exit` on the
 * way out are what make four harts safe without auditing every structure in
 * this kernel. **Which is exactly why it is counted.** Every theory about
 * the four-hart race that ends "but the lock prevents that" rests on this
 * number being one, and nothing had ever checked it. */
static uint32_t inside_the_kernel;
static uint32_t most_inside;

uint32_t trap_most_harts_inside(void) {
    return most_inside;
}

/* What each hart last brought into the kernel, read by `trap_report_hart`.
 * `entered` and `locked` differ while a hart waits for the kernel lock;
 * neither moving means the hart never reached C at all. */
static struct {
    uint64_t scause, sepc, stval;
    uint32_t entered, locked;
} last_trap[SMP_MAX_HARTS];

void trap_report_hart(uint32_t index) {
    if (index >= SMP_MAX_HARTS) {
        return;
    }
    kprintf("trap: hart index %u entered %u locked %u; last %s sepc %016llx stval %016llx\n",
            index, last_trap[index].entered, last_trap[index].locked,
            trap_cause_name(last_trap[index].scause),
            (unsigned long long)last_trap[index].sepc, (unsigned long long)last_trap[index].stval);
}

/* User time, per hart: when the hart last went to user mode (0: it is in
 * the kernel), and the total. Each is written only by its own hart. */
static struct {
    uint64_t entered_user_at;
    uint64_t user_ns;
} user_time[SMP_MAX_HARTS];

/* Trap counts by cause, written under the kernel lock (`note_trap`). */
static uint64_t cause_counts[2][TRAP_CAUSES];
static void (*user_time_sink)(uint64_t ns);

uint64_t trap_cause_count(bool interrupt, uint32_t code) {
    return code < TRAP_CAUSES ? cause_counts[interrupt ? 1 : 0][code] : 0u;
}

void trap_set_user_time_sink(void (*sink)(uint64_t ns)) {
    user_time_sink = sink;
}

static void count_cause(uint64_t scause) {
    uint64_t code = scause & ~SCAUSE_INTERRUPT;
    cause_counts[(scause & SCAUSE_INTERRUPT) != 0 ? 1 : 0][code < TRAP_CAUSES ? code : 0u]++;
}

uint64_t trap_user_ns(uint32_t index) {
    return index < SMP_MAX_HARTS ? user_time[index].user_ns : 0u;
}

/* Who is told the time at each return to a program (the vDSO's coarse
 * clock): the reading is taken here anyway. */
static void (*time_sink)(uint64_t now_ns);

void trap_set_time_sink(void (*sink)(uint64_t now_ns)) {
    time_sink = sink;
}

void trap_note_entering_user(void) {
    uint32_t h = smp_hart_index();
    if (h < SMP_MAX_HARTS) {
        user_time[h].entered_user_at = timer_ns();
        if (time_sink != NULL) {
            time_sink(user_time[h].entered_user_at);
        }
    }
}

/* Closes the stretch in user mode a trap from user mode ends. */
static void note_leaving_user(const struct trapframe *tf) {
    uint32_t h = smp_hart_index();
    if (h >= SMP_MAX_HARTS || (tf->sstatus & (1ull << 8)) != 0 ||
        user_time[h].entered_user_at == 0) {
        return;
    }
    {
        uint64_t ns = timer_ns() - user_time[h].entered_user_at;
        user_time[h].user_ns += ns;
        if (user_time_sink != NULL) {
            user_time_sink(ns);
        }
    }
    user_time[h].entered_user_at = 0;
}

/* Opens one on the way back, on whichever hart the thread now runs. */
static void note_returning_to_user(const struct trapframe *tf) {
    if ((tf->sstatus & (1ull << 8)) == 0) {
        trap_note_entering_user();
    }
}

void trap_last(uint32_t index, uint64_t out[3]) {
    if (index >= SMP_MAX_HARTS) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    out[0] = last_trap[index].scause;
    out[1] = last_trap[index].sepc;
    out[2] = last_trap[index].stval;
}

/* **Where a system call's cycles go** (the Firefox investigation, 2027-01-01: a call that does nothing cost
 * 7.4 us here against 0.2 us on Linux). While `trap_cost_on`, each system call numbered `trap_cost_call` leaves
 * the cycles between eight marks along its way; `/proc/trapcost` gives the sums. Off, it is one load a mark. */
#define COST_MARKS 11u
static uint64_t cost_sum[COST_MARKS], cost_calls, cost_last[SMP_MAX_HARTS];
static uint8_t cost_on;
static uint64_t cost_call = 173; /* getppid */

/* Finer points inside the marks, set from the modules a call passes through (`trap_cost_point`): the cycles
 * from the point or mark before, for the measured call only. */
#define COST_POINTS 32u
static uint64_t point_sum[COST_POINTS], point_last[SMP_MAX_HARTS];
static uint8_t point_active[SMP_MAX_HARTS];

static inline uint64_t cycles_now(void);

void trap_cost_point(uint32_t point) {
    uint32_t h;
    uint64_t now;
    if (!cost_on) {
        return;
    }
    h = smp_hart_index();
    if (h >= SMP_MAX_HARTS || !point_active[h] || point >= COST_POINTS) {
        return;
    }
    now = cycles_now();
    point_sum[point] += now - point_last[h];
    point_last[h] = now;
}

void trap_cost_points(uint64_t sums[32]) {
    for (uint32_t i = 0; i < COST_POINTS; i++) {
        sums[i] = point_sum[i];
    }
}

static inline uint64_t cycles_now(void) {
    uint64_t c;
    __asm__ volatile("rdcycle %0" : "=r"(c));
    return c;
}

static inline void cost_mark(const struct trapframe *tf, uint32_t mark) {
    uint32_t h;
    uint64_t now;
    if (!cost_on || tf->scause != EXC_ECALL_FROM_U || tf->x[17] != cost_call) {
        return;
    }
    h = smp_hart_index();
    now = cycles_now();
    if (h < SMP_MAX_HARTS && cost_last[h] != 0u) {
        cost_sum[mark] += now - cost_last[h]; /* mark 0: from the last call's end, through the program, to this entry */
    }
    if (h < SMP_MAX_HARTS) {
        point_active[h] = mark != 10u;
        point_last[h] = now;
    }
    cost_calls += mark == 0u ? 1u : 0u;
    cost_sum[9] += mark == 0u ? tf->x[0] : 0u; /* of mark 0's span: from the last way out's first instruction to this entry's twentieth */
    cost_last[h < SMP_MAX_HARTS ? h : 0u] = now;
}

void trap_cost(bool on, uint64_t call) {
    for (uint32_t i = 0; i < COST_MARKS; i++) {
        cost_sum[i] = 0;
    }
    for (uint32_t i = 0; i < COST_POINTS; i++) {
        point_sum[i] = 0;
    }
    cost_calls = 0;
    cost_call = call;
    cost_on = on ? 1u : 0u;
}

void trap_cost_read(uint64_t sums[11], uint64_t *calls) {
    for (uint32_t i = 0; i < COST_MARKS; i++) {
        sums[i] = cost_sum[i];
    }
    *calls = cost_calls;
}

/* What one read of the cycle counter costs, in timer ticks per thousand reads (the timer is the only other clock). */
uint64_t trap_ticks_of_a_thousand_cycle_reads(void) {
    uint64_t t0, t1, c = 0;
    __asm__ volatile("rdtime %0" : "=r"(t0));
    for (uint32_t i = 0; i < 1000u; i++) {
        __asm__ volatile("rdcycle %0" : "=r"(c));
    }
    (void)c;
    __asm__ volatile("rdtime %0" : "=r"(t1));
    return t1 - t0;
}

/* The same for a thousand additions, as the measure's own floor. */
uint64_t trap_ticks_of_a_thousand_additions(void) {
    uint64_t t0, t1;
    volatile uint64_t c = 0;
    __asm__ volatile("rdtime %0" : "=r"(t0));
    for (uint32_t i = 0; i < 1000u; i++) {
        c += i;
    }
    __asm__ volatile("rdtime %0" : "=r"(t1));
    return t1 - t0;
}

uint64_t trap_cost_of_a_time_read(void) {
    uint64_t t, c0 = cycles_now();
    for (uint32_t i = 0; i < 1000u; i++) {
        __asm__ volatile("rdtime %0" : "=r"(t));
    }
    (void)t;
    return (cycles_now() - c0) / 1000u;
}

/* Every trap by cause, counted at the entry, before any lock and whichever way it is then served. Loosely. */
static uint64_t every_entry[2][16];

void trap_every_entry(uint64_t out[2][16]) {
    for (uint32_t i = 0; i < 32u; i++) {
        out[i / 16u][i % 16u] = every_entry[i / 16u][i % 16u];
    }
}

/* Who is told where each timer interrupt found the hart (kernel/pcsample.h). NULL: nobody. */
static void (*sampler)(uint64_t pc, bool from_user);

void trap_set_sampler(void (*take)(uint64_t pc, bool from_user)) {
    sampler = take;
}

/* Records a trap against the hart taking it, before and after the lock. */
static void note_trap(const struct trapframe *tf, bool after_lock) {
    uint32_t h = smp_hart_index();
    if (h >= SMP_MAX_HARTS) {
        return;
    }
    if (!after_lock) {
        every_entry[(tf->scause & SCAUSE_INTERRUPT) != 0 ? 1 : 0][(tf->scause & 15u)]++;
        if (sampler != NULL && tf->scause == (SCAUSE_INTERRUPT | IRQ_S_TIMER)) {
            sampler(tf->sepc, came_from_user(tf));
        }
        last_trap[h].scause = tf->scause;
        last_trap[h].sepc = tf->sepc;
        last_trap[h].stval = tf->stval;
        last_trap[h].entered++;
        return;
    }
    last_trap[h].locked++;
    count_cause(tf->scause);
}

/* An external interrupt is claimed before the kernel lock is asked for, so
 * a source whose handler needs no lock is served at once (E2.6: a vsync
 * waited up to 61 ms behind the lock, and frames were lost). Claim and
 * complete are one register, so a handler cannot end the interrupt without
 * also being ready for the next — which the GIC on the architecture this
 * came from allowed you to get wrong. Answers the claimed source, 0 for
 * none; `served` says whether the trap is over. */
static uint32_t claim_an_external(const struct trapframe *tf, bool *served) {
    uint32_t irq;
    *served = false;
    if ((tf->scause & SCAUSE_INTERRUPT) == 0 ||
        (tf->scause & ~SCAUSE_INTERRUPT) != IRQ_S_EXTERNAL) {
        return 0u;
    }
    irq = plic_claim();
    if (irq == 0u) {
        *served = true; /* another hart claimed it first: nothing to do, no lock */
        return 0u;
    }
    if (irq_is_lockless(irq)) {
        irq_dispatch(irq);
        plic_complete(irq);
        irq_completed(irq);
        *served = true;
    }
    return irq;
}

/* Everything but a lockless interrupt: under the kernel lock. */
static void handle_with_the_lock(struct trapframe *tf, uint32_t claimed) {
    bool took = lock_enter != NULL && lock_enter();
    cost_mark(tf, 3);
    note_trap(tf, true);
    /* The cause, so that the longest hold can be attributed to a kind of trap
     * rather than to `trap_handle`, which is where every one of them takes
     * the lock. A syscall overwrites this with its own number. */
    if (lock_tag != NULL) {
        lock_tag(tf->scause);
    }
    uint32_t now = __atomic_add_fetch(&inside_the_kernel, 1u, __ATOMIC_RELAXED);
    most_inside = now > most_inside ? now : most_inside;
    check_the_entry_agrees(tf);
    cost_mark(tf, 4);
    if ((tf->scause & SCAUSE_INTERRUPT) != 0 &&
        handle_interrupt(tf->scause & ~SCAUSE_INTERRUPT, claimed)) {
        on_the_way_back(tf);
    } else if (expected_handler != NULL && expected_handler(tf)) {
        cost_mark(tf, 5);
        on_the_way_back(tf);
        cost_mark(tf, 6);
    } else {
        /* Does not return: the lock stays held, which is correct for a
         * machine that is about to stop. */
        unexpected(tf);
    }
    __atomic_sub_fetch(&inside_the_kernel, 1u, __ATOMIC_RELAXED);
    note_returning_to_user(tf);
    cost_mark(tf, 7);
    if (lock_exit != NULL) {
        lock_exit(took);
    }
    cost_mark(tf, 8);
}

/* Routed sources that turned out to need the lock: completed unserved. */
static uint64_t misrouted;

void trap_serve_lockless_while_waiting(void) {
    uint64_t pending;
    uint32_t irq;
    __asm__ volatile("csrr %0, sip" : "=r"(pending));
    if ((pending & (1ull << 9)) == 0 || !plic_this_hart_takes_routed_only()) {
        return;
    }
    irq = plic_claim();
    if (irq == 0u) {
        return;
    }
    if (irq_is_lockless(irq)) {
        irq_dispatch(irq);
    } else {
        __atomic_add_fetch(&misrouted, 1u, __ATOMIC_RELAXED);
    }
    plic_complete(irq);
    irq_completed(irq);
}

/* ── calls that take no lock ──────────────────────────────────────────────
 *
 * A system call that only reads what cannot change under it (the clock, the
 * caller's own ids) is answered here, before the kernel lock is asked for:
 * four thousand `clock_gettime` a second each waited for the lock behind
 * whatever held it (Firefox, 2026-12-24). The kernel says which calls
 * (`trap_set_fast_call`); a call it declines goes on as every other.
 *
 * Its answer may have to be stored in the program's memory, and without the
 * lock another thread of the program can unmap that memory at any moment.
 * So the store is made by two instructions the trap handler knows
 * (`trap_store_pair_raw`): a fault in them is turned into "did not store"
 * rather than taken as a kernel fault, and the caller takes the slow way. */
static bool (*fast_call)(struct trapframe *tf);
static uint64_t store_guarded[SMP_MAX_HARTS]; /* nonzero while this hart is in the guarded store */
static uint64_t fast_calls[SMP_MAX_HARTS], store_faults[SMP_MAX_HARTS];

extern int trap_store_pair_raw(uint64_t at, uint64_t first, uint64_t second);
extern char trap_store_pair_fault[];

void trap_set_fast_call(bool (*call)(struct trapframe *tf)) {
    fast_call = call;
}

int trap_store_user_pair(uint64_t at, uint64_t first, uint64_t second) {
    uint32_t h = smp_hart_index();
    int failed;
    if (h >= SMP_MAX_HARTS) {
        return 1;
    }
    store_guarded[h] = 1;
    failed = trap_store_pair_raw(at, first, second);
    store_guarded[h] = 0;
    return failed;
}

extern int trap_load_word_raw(uint64_t at, uint32_t *out);

int trap_load_user_word(uint64_t at, uint32_t *out) {
    uint32_t h = smp_hart_index();
    int failed;
    if (h >= SMP_MAX_HARTS) {
        return 1;
    }
    store_guarded[h] = 1;
    failed = trap_load_word_raw(at, out);
    store_guarded[h] = 0;
    return failed;
}

void trap_fast_call_counts(uint64_t *answered, uint64_t *stores_refused) {
    *answered = 0, *stores_refused = 0;
    for (uint32_t h = 0; h < SMP_MAX_HARTS; h++) {
        *answered += fast_calls[h];
        *stores_refused += store_faults[h];
    }
}

/* A fault of the guarded store or the guarded load, from the kernel, at their
 * instructions: resumed at the label that answers "did not". */
static bool recover_a_guarded_store(struct trapframe *tf) {
    uint32_t h = smp_hart_index();
    uint64_t cause = tf->scause;
    bool in_the_store = tf->sepc >= (uint64_t)(uintptr_t)trap_store_pair_raw &&
                        tf->sepc < (uint64_t)(uintptr_t)trap_store_pair_fault;
    if (h >= SMP_MAX_HARTS || store_guarded[h] == 0 || !in_the_store || (tf->sstatus & (1ull << 8)) == 0 ||
        (cause != EXC_STORE_PAGE_FAULT && cause != EXC_STORE_FAULT && cause != EXC_LOAD_PAGE_FAULT &&
         cause != EXC_LOAD_FAULT)) {
        return false;
    }
    store_faults[h]++;
    tf->sepc = (uint64_t)(uintptr_t)trap_store_pair_fault;
    return true;
}

/* **A short call that slept may have to be finished the long way's way** (plan K4.2, stage 3): its
 * answer is in the frame, and what is left is what the way back does under the kernel lock (a signal,
 * a preemption, an end). The short call asks with `trap_finish_under_the_lock`; `finish` is its own
 * part of that, run first under the lock. */
static bool finish_wanted[SMP_MAX_HARTS];
static void (*fast_finish)(struct trapframe *tf);

void trap_set_fast_finish(void (*finish)(struct trapframe *tf)) {
    fast_finish = finish;
}

void trap_finish_under_the_lock(void) {
    uint32_t h = smp_hart_index();
    if (h < SMP_MAX_HARTS) {
        finish_wanted[h] = true;
    }
}

static void finish_with_the_lock(struct trapframe *tf) {
    bool took = lock_enter != NULL && lock_enter();
    note_trap(tf, true);
    if (lock_tag != NULL) {
        lock_tag(tf->scause);
    }
    (void)__atomic_add_fetch(&inside_the_kernel, 1u, __ATOMIC_RELAXED);
    if (fast_finish != NULL) {
        fast_finish(tf);
    }
    on_the_way_back(tf);
    (void)__atomic_sub_fetch(&inside_the_kernel, 1u, __ATOMIC_RELAXED);
    note_returning_to_user(tf);
    if (lock_exit != NULL) {
        lock_exit(took);
    }
}

/* A system call from a program that the kernel answers without its lock. The call may have slept:
 * the hart is asked for again afterwards. */
static bool answer_without_the_lock(struct trapframe *tf) {
    uint32_t h = smp_hart_index();
    if (tf->scause != EXC_ECALL_FROM_U || fast_call == NULL || h >= SMP_MAX_HARTS || !fast_call(tf)) {
        return false;
    }
    h = smp_hart_index();
    fast_calls[h < SMP_MAX_HARTS ? h : 0u]++;
    return true;
}

/* Whether the short call that just answered asked to be finished under the lock; asked once. */
static bool finish_was_asked(void) {
    uint32_t h = smp_hart_index();
    bool asked = h < SMP_MAX_HARTS && finish_wanted[h];
    if (asked) {
        finish_wanted[h] = false;
    }
    return asked;
}

/* **A poke taken in the kernel asks for no lock** (plan K4.2, stage 2e): its whole handler is to
 * clear the pending bit, and the question it raises ("what should this hart run?") is the
 * scheduling loop's, asked under the scheduler's lock once the wait it ended returns. It took the
 * kernel lock, behind every hart that was in a system call, to do nothing. A poke taken in user mode
 * goes the long way: the thread's way back may be to leave its hart. */
static uint64_t pokes_without_the_lock;

uint64_t trap_pokes_without_the_lock(void) {
    return pokes_without_the_lock;
}

static bool a_poke_in_the_kernel(const struct trapframe *tf) {
    if (tf->scause != (SCAUSE_INTERRUPT | IRQ_S_SOFTWARE) || came_from_user(tf)) {
        return false;
    }
    __asm__ volatile("csrc sip, %0" : : "r"(2ull));
    software_interrupts++;
    pokes_without_the_lock++;
    return true;
}

/* **A timer tick taken in a program asks for no kernel lock when it can** (plan K4.2, stage 3). The
 * kernel's part says how it went (`trap_set_free_tick`): 0 not this way and nothing done, 1 served and
 * the program goes on, 2 served and the way back is made under the lock (a preemption, a signal). */
static int (*free_tick)(void);

void trap_set_free_tick(int (*tick)(void)) {
    free_tick = tick;
}

/* The way back alone, under the lock: the tick itself was served without it. */
static void way_back_with_the_lock(struct trapframe *tf) {
    bool took = lock_enter != NULL && lock_enter();
    note_trap(tf, true);
    if (lock_tag != NULL) {
        lock_tag(tf->scause);
    }
    (void)__atomic_add_fetch(&inside_the_kernel, 1u, __ATOMIC_RELAXED);
    on_the_way_back(tf);
    (void)__atomic_sub_fetch(&inside_the_kernel, 1u, __ATOMIC_RELAXED);
    note_returning_to_user(tf);
    if (lock_exit != NULL) {
        lock_exit(took);
    }
}

/* **A page fault answered without the kernel lock** (plan K4.3, step 4b): the memory code is asked first
 * whether this is the simple kind it can serve under the process's own lock; one it declines goes on as
 * every other. NULL: none is. */
static bool (*fast_fault)(struct trapframe *tf);

void trap_set_fast_fault(bool (*fault)(struct trapframe *tf)) {
    fast_fault = fault;
}

static bool a_fault_without_the_lock(struct trapframe *tf) {
    uint64_t code = tf->scause;
    if (fast_fault == NULL || !came_from_user(tf) || (code != EXC_LOAD_PAGE_FAULT && code != EXC_STORE_PAGE_FAULT)) {
        return false;
    }
    return fast_fault(tf);
}

/* **A poke taken in a program without the kernel lock**, when the kernel's part says it may
 * (`trap_set_free_poke`; asked first with `false`, which does nothing): the pending bit cleared, then as a
 * free tick: 1 the program goes on (perhaps after giving its hart up and getting one back), 2 the way back
 * is made under the lock. */
static int (*free_poke)(bool really);

void trap_set_free_poke(int (*poke)(bool really)) {
    free_poke = poke;
}

static bool a_poke_without_the_lock(struct trapframe *tf) {
    if (tf->scause != (SCAUSE_INTERRUPT | IRQ_S_SOFTWARE) || !came_from_user(tf) || free_poke == NULL ||
        free_poke(false) == 0) {
        return false;
    }
    __asm__ volatile("csrc sip, %0" : : "r"(2ull));
    software_interrupts++;
    if (free_poke(true) == 1) {
        note_returning_to_user(tf);
    } else {
        way_back_with_the_lock(tf);
    }
    return true;
}

static bool a_tick_without_the_lock(struct trapframe *tf) {
    int how;
    if (tf->scause != (SCAUSE_INTERRUPT | IRQ_S_TIMER) || !came_from_user(tf) || free_tick == NULL) {
        return false;
    }
    how = free_tick();
    if (how == 1) {
        note_returning_to_user(tf);
    } else if (how == 2) {
        way_back_with_the_lock(tf);
    }
    return how != 0;
}

void trap_handle(struct trapframe *tf) {
    bool served;
    uint32_t claimed;
    if (recover_a_guarded_store(tf)) {
        return;
    }
    cost_mark(tf, 0);
    note_leaving_user(tf);
    note_trap(tf, false);
    cost_mark(tf, 1);
    if (answer_without_the_lock(tf)) {
        if (finish_was_asked()) {
            finish_with_the_lock(tf);
        } else {
            note_returning_to_user(tf);
        }
        return;
    }
    if (a_poke_in_the_kernel(tf)) {
        note_returning_to_user(tf);
        return;
    }
    if (a_fault_without_the_lock(tf)) {
        note_returning_to_user(tf);
        return;
    }
    if (a_tick_without_the_lock(tf) || a_poke_without_the_lock(tf)) {
        return;
    }
    claimed = claim_an_external(tf, &served);
    if (served) {
        note_returning_to_user(tf);
        return;
    }
    cost_mark(tf, 2);
    handle_with_the_lock(tf, claimed);
    cost_mark(tf, 10);
}

void trap_enable_interrupts(void) {
    __asm__ volatile("csrsi sstatus, 2" : : : "memory"); /* SIE */
}

void trap_wait_for_interrupt(void) {
    __asm__ volatile("wfi\n\tcsrsi sstatus, 2\n\tnop\n\tcsrci sstatus, 2" : : : "memory");
    timer_forget_the_cycles(); /* the cycle counter may have stood still */
}

void trap_disable_interrupts(void) {
    __asm__ volatile("csrci sstatus, 2" : : : "memory");
}

void trap_init_cpu(void) {
    /* Direct mode: every cause enters at one address. Vectored mode exists
     * and buys nothing here — the handler reads scause either way. */
    __asm__ volatile("csrw stvec, %0" : : "r"((uint64_t)(uintptr_t)trap_entry));
}
