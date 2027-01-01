#include "arch/riscv/timer.h"

#include <stddef.h>

#include "arch/riscv/cache.h"
#include "arch/riscv/sbi.h"
#include "arch/riscv/sbifw.h"
#include "arch/riscv/smp.h"
#include "core/errno.h"
#include "core/console.h"

/* The supervisor interrupt-enable bit for the timer. */
#define SIE_STIMER (1ull << 5)
/* Supervisor software interrupt: how one hart wakes another. */
#define SIE_SSOFT (1ull << 1)

static struct {
    uint64_t frequency;  /* counter ticks per second, from the device tree */
    uint64_t whole_ns;   /* nanoseconds a count, when that is a whole number; else 0 */
    uint64_t interval;   /* counter ticks between ticks of ours */
    uint64_t next;       /* the deadline currently armed */
    uint64_t ticks;
    uint32_t hz;
    bool up;
    /* True once a scheduler arms the timer itself. Before that it ticks
     * periodically, because the boot path proves the clock by counting. */
    bool handed_over;
} timer;

void timer_take_over(void) {
    timer.handed_over = true;
}

/* What a restored kernel adds to the counter (`timer_continue_from`): the
 * counter starts again from 0 at every boot, and the saved kernel's every
 * deadline and timestamp was counted from its own boot. 0 otherwise. */
static uint64_t counter_offset;

/* How often the counter was read and the comparator set: each is a trap
 * into the firmware on this machine (`rdtime` is emulated there), so they are
 * a cost worth seeing (`/proc/klock`). Counted loosely: no lock, no atomics. */
static uint64_t counter_reads, comparator_sets, arms_left_alone;
static bool lazy_arming = true; /* `minikern.eagertimer` is the control */

void timer_firmware_calls(uint64_t *reads, uint64_t *sets, uint64_t *left_alone) {
    *reads = counter_reads;
    *sets = comparator_sets;
    *left_alone = arms_left_alone;
}

void timer_arm_only_for_sooner(bool on) {
    lazy_arming = on;
}

uint64_t timer_now(void) {
    uint64_t t;
    __asm__ volatile("rdtime %0" : "=r"(t));
    counter_reads++;
    return t + counter_offset;
}

/* A deadline as the comparator takes it: the raw counter, without the
 * offset; one that is already due fires at once. */
static uint64_t raw_counter(uint64_t at) {
    return at > counter_offset ? at - counter_offset : 1u;
}

/* Each hart's own next deadline and its own tick count.
 *
 * **Per hart, because the comparator is.** `sbi_set_timer` arms the timer of
 * the hart that calls it, so a shared deadline would have whichever hart
 * ticked first advance it for everyone — and every other hart would then
 * arm a deadline already in the past, taking an interrupt immediately, for
 * ever. One shared variable is the difference between a 100 Hz tick and an
 * interrupt storm on three cores. */
/* Each hart's **periodic** schedule, and separately the one-off wake it has
 * been asked for. Two numbers rather than one because the comparator holds
 * whichever comes first, and conflating them makes a sleep shift the clock:
 * the periodic deadline must survive an early wake-up untouched. */
/* One struct per hart rather than three parallel arrays, **padded to a cache
 * line**: three arrays indexed by hart put four harts' deadlines in one line,
 * so each hart's rearm invalidated the line the other three read. One struct
 * per hart puts each hart's three values together and nobody else's with
 * them. (Not measurable under an emulator that models no caches; see
 * `cache.h`.) */
struct hart_timer {
    uint64_t next_deadline; /* the periodic schedule */
    uint64_t extra_wake;    /* a one-off wake that was asked for, or 0 */
    uint64_t ticks;
    /* ── dynticks ──────────────────────────────────────────────────────
     * What this hart's comparator currently holds, in counter units, and
     * how many interrupts it has taken. `armed` is 0 when the hart has no
     * deadline at all — which is the state a hart with one runnable thread
     * and nothing asleep should be in, and the thing the Phase 1 test
     * measures. */
    uint64_t armed;
    uint64_t interrupts;
    bool serving; /* inside its timer interrupt: what was due is being seen to, though nothing is armed */
} CACHE_ALIGNED;

static struct hart_timer per_hart[SMP_MAX_HARTS];

/* Counter units for a time in nanoseconds. */
/* Nanoseconds for a counter value, which is the other direction. */
/* **One multiplication where the counter's period is a whole number of
 * nanoseconds** (250 on the board, 100 on QEMU): the general form is three
 * 64-bit divisions, and the scheduler converts at every switch. */
static uint64_t ns_of_counter(uint64_t at) {
    if (timer.whole_ns != 0) {
        return at * timer.whole_ns;
    }
    return timer.frequency == 0 ? 0 : at / timer.frequency * 1000000000ull +
                                          (at % timer.frequency) * 1000000000ull /
                                              timer.frequency;
}

static uint64_t counter_of_ns(uint64_t ns) {
    if (timer.whole_ns != 0) {
        return ns / timer.whole_ns;
    }
    return timer.frequency == 0 ? 0u
                                : (ns / 1000000000ull) * timer.frequency +
                                      (ns % 1000000000ull) * timer.frequency / 1000000000ull;
}

/* Arms the comparator for whichever of the two deadlines comes first. */
static void arm_comparator(uint32_t me) {
    uint64_t at = per_hart[me].next_deadline;
    if (per_hart[me].extra_wake != 0 && per_hart[me].extra_wake < at) {
        at = per_hart[me].extra_wake;
    }
    sbi_set_timer(raw_counter(at));
}

void timer_wake_at(uint64_t ns) {
    uint32_t me = smp_hart_index();
    uint64_t at = counter_of_ns(ns);
    if (timer.handed_over) {
        /* **One path once the scheduler owns the timer.** Two ways of
         * arming the same comparator is two ideas of what it holds: this
         * one used to write it directly while `timer_arm_at` tracked what
         * it had written, so each could undo the other — and a deadline
         * that is silently dropped is a thread that never wakes. */
        timer_arm_at(ns);
        return;
    }
    if (!timer.up || at == 0) {
        return;
    }
    if (per_hart[me].extra_wake == 0 || at < per_hart[me].extra_wake) {
        per_hart[me].extra_wake = at;
        arm_comparator(me);
    }
}

int timer_init(const struct fdt *fdt, uint32_t hz) {
    return timer_init_at(fdt_get_u32(fdt, "/cpus", "timebase-frequency", 0), hz);
}

int timer_init_at(uint64_t freq, uint32_t hz) {
    if (freq == 0 || hz == 0) {
        return KERR_NOENT;
    }
    timer.frequency = freq;
    timer.whole_ns = 1000000000ull % freq == 0 ? 1000000000ull / freq : 0u;
    timer.hz = hz;
    timer.interval = freq / hz;
    timer.interval = timer.interval == 0 ? 1 : timer.interval;
    timer.up = true;
    per_hart[smp_hart_index()].next_deadline = timer_now() + timer.interval;
    arm_comparator(smp_hart_index());
    /* Enabling the source is separate from enabling interrupts at all: the
     * caller decides when the kernel is ready to be interrupted.
     *
     * **Both sources, the same pair every other hart enables.** This
     * enabled the timer alone, and the asymmetry was invisible because it
     * only cost something in one direction: a hart that cannot take a
     * software interrupt still wakes from `wfi` when one arrives, so the
     * idle poke worked, and nothing else poked a *busy* hart. The moment
     * one did — to make a thread leave a hart — the interrupt aimed at the
     * boot hart went nowhere, and the thread stopped at the next periodic
     * tick instead: measured, a 6,181 µs wait where the others took
     * microseconds. A poke that is silently dropped by exactly one hart is
     * the shape of defect this kernel has paid for repeatedly. */
    __asm__ volatile("csrs sie, %0" : : "r"(SIE_STIMER | SIE_SSOFT));
    return KERR_OK;
}

/* Arms this hart's timer and lets it take the interrupt. Every hart calls
 * it for itself; `timer_init` must have read the frequency first. */
int timer_init_cpu(void) {
    uint32_t me = smp_hart_index();
    if (!timer.up) {
        return KERR_NODEV;
    }
    per_hart[me].next_deadline = timer_now() + timer.interval;
    per_hart[me].extra_wake = 0;
    arm_comparator(me);
    /* Timer **and** software interrupts: without the second, a hart in
     * `wfi` with no deadline of its own can only be woken by its own clock,
     * and a dynticks hart does not have one. */
    __asm__ volatile("csrs sie, %0" : : "r"(SIE_STIMER | SIE_SSOFT));
    return KERR_OK;
}

/* Arms the next tick, one interval from the deadline that just passed — not
 * from *now*, so a slow handler does not make the clock drift. */
static void timer_rearm(void) {
    uint32_t me = smp_hart_index();
    /* A one-off wake has now happened, whichever deadline it was that
     * fired: it is not owed again. */
    per_hart[me].extra_wake = 0;
    /* Only advance the periodic schedule when its deadline has actually
     * passed. An early interrupt — one somebody asked for with
     * `timer_wake_at` — must leave the tick where it was, or every sleep
     * would shift the clock. */
    if (timer_now() >= per_hart[me].next_deadline) {
        /* From the deadline that passed, not from now: a handler that took
         * a while must not push the next tick out by however long it took,
         * or the clock drifts by exactly the kernel's own cost. */
        per_hart[me].next_deadline += timer.interval;
        if (per_hart[me].next_deadline < timer_now()) {
            /* Unless it fell so far behind that catching up would mean a
             * storm of back-to-back ticks. Then the clock has lost time,
             * which is honest, rather than spending the next second making
             * it up. */
            per_hart[me].next_deadline = timer_now() + timer.interval;
        }
    }
    arm_comparator(me);
}

/* A deadline so far away it will not arrive: what "no timer" is spelled as,
 * since there is no way to switch the comparator off. */
#define TIMER_NEVER ((uint64_t)-1)

/* **The one place that changes this hart's timer state.**
 *
 * `armed` and the comparator are two records of the same fact, and keeping
 * them in step is not something to spread around: every path that fires,
 * disarms or arms goes through here, so "armed is non-zero exactly when the
 * comparator holds a live deadline and the interrupt is enabled" is an
 * invariant of one function rather than a convention several functions try
 * to honour.
 *
 * `at` of 0 means "no deadline": the interrupt is masked, because the
 * comparator cannot be switched off and an expired one left enabled is a
 * hart that takes the same interrupt for ever. */
static void set_hart_timer(uint32_t me, uint64_t at) {
    per_hart[me].armed = at;
    if (at == 0) {
        __asm__ volatile("csrc sie, %0" : : "r"(SIE_STIMER) : "memory");
        return;
    }
    comparator_sets++;
    sbi_set_timer(raw_counter(at));
    __asm__ volatile("csrs sie, %0" : : "r"(SIE_STIMER) : "memory");
}

void timer_arm_at(uint64_t ns) {
    uint32_t me = smp_hart_index();
    uint64_t rounded = ((ns + TIMER_GRANULARITY_NS - 1u) / TIMER_GRANULARITY_NS) *
                       TIMER_GRANULARITY_NS;
    uint64_t at = counter_of_ns(rounded);
    if (!timer.up || at == 0) {
        return;
    }
    if (per_hart[me].armed == at) {
        return; /* already waiting for exactly this: no firmware call */
    }
    if (lazy_arming && per_hart[me].armed != 0 && per_hart[me].armed < at) {
        /* **Armed for sooner already.** The interrupt comes early once, finds
         * nothing due, and whoever runs next arms for what is due then. The
         * scheduler asks at every thread switch, nearly always for a little
         * later than the last time, and each ask was a call into the
         * firmware with the kernel lock held: 42,000 a second under Firefox. */
        arms_left_alone++;
        return;
    }
    set_hart_timer(me, at);
}

void timer_disarm(void) {
    uint32_t me = smp_hart_index();
    if (!timer.up) {
        return;
    }
    /* **No early-out on "already disarmed".**
     *
     * It is tempting and it is wrong, because the two records are not the
     * same thing: `armed` is what was asked for and the comparator is what
     * the hardware will do. A timer interrupt clears the first and leaves
     * the second holding a time that has now passed, so an early-out here
     * skips the mask, the pending interrupt is taken again the instant it
     * returns, and the hart does nothing else for ever.
     *
     * Measured: a storm of supervisor timer interrupts that looked exactly
     * like a load access fault, because **both report cause 5** and only
     * the interrupt bit tells them apart. The program made four syscalls
     * and then never ran another instruction of its own.
     *
     * `set_hart_timer` is unconditional, which is the point of having one
     * place: the question "is it already in that state?" is the question
     * that got this wrong. */
    set_hart_timer(me, 0);
}

uint64_t timer_armed_ns_of(uint32_t hart) {
    if (!timer.up || hart >= SMP_MAX_HARTS || per_hart[hart].armed == 0) {
        return 0;
    }
    return ns_of_counter(per_hart[hart].armed);
}

bool timer_serving_of(uint32_t hart) {
    return hart < SMP_MAX_HARTS && __atomic_load_n(&per_hart[hart].serving, __ATOMIC_ACQUIRE);
}

uint64_t timer_interrupts_of(uint32_t hart_index) {
    return hart_index < SMP_MAX_HARTS ? per_hart[hart_index].interrupts : 0u;
}

/* Twelve: a board boot registers up to eight beat hooks (two thermal, the
 * governor, two network, the console, the display, cpuwhy), and with room
 * for four the later ones were refused — every caller ignored the result,
 * so the console poll or the display refresh could vanish without a word.
 * A refusal now prints its hook. */
#define TICK_HOOKS 12u

static void (*tick_hooks[TICK_HOOKS])(void);
/* **One housekeeping hook and when it next runs.** A periodic hook keeps
 * its own due time; a "when" hook says it live through `next_ns` (0 = it
 * has nothing pending), and `due` is then the floor — one beat after its
 * last run — so a deadline stuck in the past costs a beat, not a storm. */
struct hk_entry {
    void (*hook)(void);
    uint64_t period_ns;
    uint64_t (*next_ns)(uint64_t now_ns);
    uint64_t due;
    uint64_t runs, total_ns, worst_ns; /* what it has cost: it runs in the interrupt, with the kernel lock */
};
static struct hk_entry housekeeping[TICK_HOOKS];

/* **The beat has no owner, and is claimed by whichever hart gets to it.**
 *
 * Two designs were tried and both were wrong in a way worth recording.
 *
 * *Armed from the scheduler*: `sched_arm_timer` runs on returns to user mode
 * and at scheduling decisions, so a kernel doing its own network work with
 * **no user process at all** never armed it. The symptom was precise — a
 * DHCP lease was obtained, because that path polls in a loop of its own, and
 * then a ping got no answer, because nothing was turning the stack's crank.
 * The kernel's final idle loop is not the scheduler, and once the scheduler
 * had taken the comparator, nothing armed that hart ever again.
 *
 * *Pinned to one hart*: a hart that owns the beat and then picks up a
 * compute-bound thread charges that thread a hundred interrupts a second and
 * runs the polling inside them — on the thread's slice, attributed to
 * nobody. Whichever thread lands there loses the property the whole model
 * exists for, and which thread that is depends on the scheduler.
 *
 * So: one due time, no owner, and whoever reaches it first advances it and
 * runs the hooks. The advance happens under the kernel lock, which is what
 * makes "first" meaningful and stops two harts polling the same beat. Which
 * harts bother to arm for it is the scheduler's choice, and it prefers one
 * that has stopped anyway — see `sched_arm_timer`. */
static uint32_t hk_runs;

uint32_t timer_housekeeping_beats(void) {
    return hk_runs;
}

/* When one hook is next due; 0 when it has nothing pending. */
static uint64_t entry_due(const struct hk_entry *e, uint64_t now) {
    uint64_t next;
    if (e->hook == NULL || e->next_ns == NULL) {
        return e->hook == NULL ? 0u : e->due;
    }
    next = e->next_ns(now);
    return next == 0u ? 0u : (next < e->due ? e->due : next);
}

/* **The answer is kept for a millisecond a hart** (2026-12-24). The scheduler
 * asks at every thread switch and every return to a program, 30,000 times a
 * second under Firefox, and each answer read the clock (a trap into the
 * firmware here) and asked every hook, the network's walking its
 * connections: 3 us with the kernel lock held. A hook's time is told in
 * milliseconds, so an answer a millisecond old makes nothing late that could
 * be told apart. A beat that ran, or a hook added or removed, ends every
 * hart's answer at once (`hooks_changed`). */
#define HOUSEKEEPING_ANSWER_NS 1000000ull
static uint64_t hooks_changed = 1;
static struct {
    uint64_t due, asked_at, as_of;
} CACHE_ALIGNED kept_due[SMP_MAX_HARTS];

static uint64_t soonest_hook(uint64_t now) {
    uint64_t soonest = 0;
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        uint64_t d = entry_due(&housekeeping[i], now);
        if (d != 0u && (soonest == 0u || d < soonest)) {
            soonest = d;
        }
    }
    return soonest;
}

uint64_t timer_housekeeping_due(void) {
    uint64_t now = timer_ns_recent(), changed = __atomic_load_n(&hooks_changed, __ATOMIC_RELAXED);
    uint32_t me = smp_hart_index();
    if (me >= SMP_MAX_HARTS) {
        return soonest_hook(now);
    }
    if (kept_due[me].as_of != changed || now - kept_due[me].asked_at >= HOUSEKEEPING_ANSWER_NS) {
        kept_due[me].due = soonest_hook(now);
        kept_due[me].asked_at = now;
        kept_due[me].as_of = changed;
    }
    return kept_due[me].due;
}

/* Runs one hook if it is due, and moves its due time on. */
/* The hook each hart is running from the timer interrupt, 0 when none: read
 * by the kernel lock's stuck report, so a beat that never returns names its
 * hook (`timer_hook_running`). */
static volatile uintptr_t hook_running[SMP_MAX_HARTS];

uintptr_t timer_hook_running(uint32_t hart_index) {
    return hart_index < SMP_MAX_HARTS ? hook_running[hart_index] : 0u;
}

static void run_hook(void (*hook)(void)) {
    uint32_t me = smp_hart_index();
    uintptr_t outer = hook_running[me];
    hook_running[me] = (uintptr_t)hook;
    hook();
    hook_running[smp_hart_index()] = outer;
}

static void count_the_run(struct hk_entry *e, uint64_t took_ns) {
    e->runs++;
    e->total_ns += took_ns;
    e->worst_ns = took_ns > e->worst_ns ? took_ns : e->worst_ns;
}

static bool run_if_due(struct hk_entry *e, uint64_t now) {
    uint64_t d = entry_due(e, now);
    if (d == 0u || now < d) {
        return false;
    }
    e->due = now + e->period_ns;
    run_hook(e->hook);
    count_the_run(e, timer_ns() - now);
    return true;
}

bool timer_housekeeping_cost(uint32_t i, struct timer_hook_cost *out) {
    if (i >= TICK_HOOKS || housekeeping[i].hook == NULL) {
        return false;
    }
    *out = (struct timer_hook_cost){(uintptr_t)housekeeping[i].hook, housekeeping[i].runs,
                                    housekeeping[i].total_ns, housekeeping[i].worst_ns};
    return true;
}

/* Runs the hooks that are due and arms for the next one — the arming is
 * what makes the beat survive a kernel with nothing else going on. */
/* **Asked of the kept answer first** (2026-12-28): every timer interrupt asked every hook when it is
 * next due (the network's walks its connections), 6.7 us of the 10 a tick held the kernel lock for
 * under a browser, to find nothing due nine times in ten. `timer_housekeeping_due` keeps the soonest
 * of them a millisecond a hart, ended at once by a beat that ran or a hook added: a hook is at most
 * that late. */
static inline uint64_t cycles_now(void) {
    uint64_t c;
    __asm__ volatile("rdcycle %0" : "=r"(c));
    return c;
}

/* Cycles the tick's housekeeping took, for `/proc/trapcost`: all of it, and of that the asking when. */
static uint64_t hk_looks, hk_cycles, hk_asking_cycles;

void timer_housekeeping_looks(uint64_t out[3]) {
    out[0] = hk_looks, out[1] = hk_cycles, out[2] = hk_asking_cycles;
}

static void housekeeping_when_due(bool may_arm);

static void housekeeping_if_due(bool may_arm) {
    uint64_t from = cycles_now();
    housekeeping_when_due(may_arm);
    hk_looks++;
    hk_cycles += cycles_now() - from;
}

static void housekeeping_when_due(bool may_arm) {
    uint64_t asked = cycles_now();
    uint64_t now = timer_ns(), next, soonest = timer_housekeeping_due();
    bool ran = false;
    hk_asking_cycles += cycles_now() - asked;
    if (soonest == 0u || now < soonest) {
        return;
    }
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        ran = run_if_due(&housekeeping[i], now) || ran;
    }
    if (!ran) {
        return;
    }
    hk_runs++;
    __atomic_add_fetch(&hooks_changed, 1u, __ATOMIC_RELAXED);
    /* Only when this scheduler owns the comparator: under the periodic
     * clock the tick is already 10 ms, and arming here would overwrite its
     * schedule. Arming is what keeps the beat alive on a hart nobody else
     * arms — the kernel's own idle loop, which is not the scheduler. */
    next = timer_housekeeping_due();
    if (may_arm && next != 0u) {
        timer_arm_at(next);
    }
}

static int add_housekeeping(void (*hook)(void), uint64_t period_ns,
                            uint64_t (*next_ns)(uint64_t now_ns)) {
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (housekeeping[i].hook == hook) {
            return KERR_OK;
        }
    }
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (housekeeping[i].hook == NULL) {
            housekeeping[i] = (struct hk_entry){hook, period_ns, next_ns, timer_ns() + period_ns, 0, 0, 0};
            __atomic_add_fetch(&hooks_changed, 1u, __ATOMIC_RELAXED);
            return KERR_OK;
        }
    }
    kprintf("timer: no room for housekeeping hook %p (%u in use)\n", (void *)hook, TICK_HOOKS);
    return KERR_NOSPC;
}

int timer_add_housekeeping_hook(void (*hook)(void)) {
    return add_housekeeping(hook, TIMER_HOUSEKEEPING_NS, NULL);
}

int timer_add_housekeeping_every(void (*hook)(void), uint64_t period_ns) {
    return add_housekeeping(hook, period_ns, NULL);
}

int timer_add_housekeeping_when(void (*hook)(void), uint64_t (*next_ns)(uint64_t now_ns)) {
    return add_housekeeping(hook, TIMER_HOUSEKEEPING_NS, next_ns);
}

void timer_remove_housekeeping_hook(void (*hook)(void)) {
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (housekeeping[i].hook == hook) {
            housekeeping[i] = (struct hk_entry){0};
            __atomic_add_fetch(&hooks_changed, 1u, __ATOMIC_RELAXED);
        }
    }
}

int timer_add_tick_hook(void (*hook)(void)) {
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (tick_hooks[i] == NULL) {
            tick_hooks[i] = hook;
            return KERR_OK;
        }
        if (tick_hooks[i] == hook) {
            return KERR_OK; /* already there: adding twice is not two ticks */
        }
    }
    return KERR_NOSPC;
}

void timer_remove_tick_hook(void (*hook)(void)) {
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (tick_hooks[i] == hook) {
            tick_hooks[i] = NULL;
        }
    }
}

/* **A tick's own part, for a caller that holds no kernel lock** (plan K4.2,
 * stage 3): the comparator acknowledged and the tick's hooks run (the
 * scheduler's, which needs only its own lock). The beat's hooks are the
 * kernel lock's, so when one is due nothing is done and false is returned:
 * the caller then takes the tick the long way. False too before the
 * scheduler owns the timer. */
bool timer_tick_quietly(void) {
    uint32_t me = smp_hart_index();
    uint64_t chores = timer.handed_over ? timer_housekeeping_due() : 0;
    if (!timer.handed_over || me >= SMP_MAX_HARTS || (chores != 0 && timer_ns() >= chores)) {
        return false;
    }
    __atomic_store_n(&per_hart[me].serving, true, __ATOMIC_RELEASE);
    per_hart[me].interrupts++;
    set_hart_timer(me, 0);
    per_hart[me].ticks++;
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (tick_hooks[i] != NULL) {
            run_hook(tick_hooks[i]);
        }
    }
    __atomic_store_n(&per_hart[smp_hart_index()].serving, false, __ATOMIC_RELEASE);
    return true;
}

static void serve_the_tick(uint32_t me);

/* The tick, with the hart marked as serving it for as long as it lasts
 * (`timer_serving_of`): its comparator is disarmed first and armed again on
 * the way out, and in between a look at "is the soonest deadline armed
 * somewhere?" found none and called a deadline lost that was being seen to. */
void timer_on_tick(void) {
    uint32_t me = smp_hart_index();
    __atomic_store_n(&per_hart[me].serving, true, __ATOMIC_RELEASE);
    serve_the_tick(me);
    __atomic_store_n(&per_hart[smp_hart_index()].serving, false, __ATOMIC_RELEASE);
}

static void serve_the_tick(uint32_t me) {
    per_hart[me].interrupts++;
    sbifw_note();
    if (timer.handed_over) {
        /* **Acknowledged here, in the one place that owns the pair.** The
         * deadline that fired is spent, so the record of it goes and the
         * interrupt is masked — the comparator still holds a time in the
         * past and an enabled interrupt against it fires again immediately.
         * Whoever wants another deadline asks for one; a hart that does not
         * ask is a hart that will not be interrupted. */
        set_hart_timer(me, 0);
        timer.ticks++;
        per_hart[me].ticks++;
        for (uint32_t i = 0; i < TICK_HOOKS; i++) {
            if (tick_hooks[i] != NULL) {
                run_hook(tick_hooks[i]);
            }
        }
        housekeeping_if_due(true);
        return;
    }
    /* A **tick** only when the periodic deadline has passed. An early
     * interrupt somebody asked for is not one, and counting it would make
     * the clock look as though it ran faster whenever something slept. */
    bool periodic = timer_now() >= per_hart[me].next_deadline;
    timer.ticks += periodic ? 1u : 0u;
    per_hart[me].ticks += periodic ? 1u : 0u;
    housekeeping_if_due(false);
    timer_rearm();
    /* Rearmed first, then the hook: a scheduler's tick may not return for a
     * long time — it is where a thread switch happens — and a timer that is
     * rearmed afterwards would stop ticking for exactly as long. */
    for (uint32_t i = 0; i < TICK_HOOKS; i++) {
        if (tick_hooks[i] != NULL) {
            tick_hooks[i]();
        }
    }
}

/* The time each hart last read (`timer_ns_recent`). Padded: a hart writes
 * its own at every read. */
static struct {
    uint64_t ns;
} CACHE_ALIGNED recent[SMP_MAX_HARTS];

/* **The time without the firmware** (the Firefox investigation, 2027-01-01). `rdtime` traps into the
 * firmware on this chip: 427 cycles a read, and a trap from a program read it four times, a system call
 * six. The cycle counter is the processor's own and costs three. So each hart keeps the last time it
 * really read and the cycle count of that moment, and for the next millisecond's worth of cycles answers
 * from the two; then it reads again, and takes from the pair of readings how long a cycle is just now
 * (the governor changes it). A hart that waited for an interrupt forgets its pair, because the counter
 * may have stood still meanwhile (`timer_forget_the_cycles`). What a hart answers never goes back.
 * `minikern.slowclock` is the control: every read the firmware's, as before. */
#define QUICK_WINDOW 1500000u      /* cycles answered from one reading: a millisecond at full speed */
#define QUICK_SCALE 20u
#define QUICK_AT_FULL_SPEED 699051u /* nanoseconds a cycle at 1.5 GHz, times 2^20 */
static struct {
    uint64_t base_ns, base_cycles, last_ns, scaled_ns_a_cycle;
} CACHE_ALIGNED quick[SMP_MAX_HARTS];
static bool quick_on = true;
static uint64_t quick_answers, quick_readings;

void timer_answer_from_the_cycles(bool on) {
    quick_on = on;
}

void timer_quick_counts(uint64_t *answers, uint64_t *readings) {
    *answers = quick_answers, *readings = quick_readings;
}

void timer_forget_the_cycles(void) {
    uint32_t me = smp_hart_index();
    if (me < SMP_MAX_HARTS) {
        quick[me].base_cycles = 0;
    }
}

/* A real reading, kept with its cycle count; and from it and the one before, how long a cycle is. */
static uint64_t read_and_keep(uint32_t me, uint64_t cycles) {
    uint64_t now = ns_of_counter(timer_now());
    uint64_t ran = cycles - quick[me].base_cycles;
    if (quick[me].base_cycles != 0u && ran > QUICK_WINDOW / 2u && ran < 64u * QUICK_WINDOW && now > quick[me].base_ns) {
        uint64_t rate = ((now - quick[me].base_ns) << QUICK_SCALE) / ran;
        if (rate > QUICK_AT_FULL_SPEED / 2u && rate < QUICK_AT_FULL_SPEED * 8u) {
            quick[me].scaled_ns_a_cycle = rate;
        }
    }
    quick[me].base_ns = now;
    quick[me].base_cycles = cycles_now();
    quick_readings++;
    return now;
}

uint64_t timer_ns(void) {
    uint32_t me = smp_hart_index();
    uint64_t cycles, ran, now;
    if (me >= SMP_MAX_HARTS || !quick_on) {
        now = ns_of_counter(timer_now());
        if (me < SMP_MAX_HARTS) {
            recent[me].ns = now;
        }
        return now;
    }
    cycles = cycles_now();
    ran = cycles - quick[me].base_cycles;
    if (quick[me].base_cycles == 0u || ran > QUICK_WINDOW) {
        now = read_and_keep(me, cycles);
    } else {
        uint64_t rate = quick[me].scaled_ns_a_cycle != 0u ? quick[me].scaled_ns_a_cycle : QUICK_AT_FULL_SPEED;
        now = quick[me].base_ns + ((ran * rate) >> QUICK_SCALE);
        quick_answers++;
    }
    now = now < quick[me].last_ns ? quick[me].last_ns : now;
    quick[me].last_ns = now;
    recent[me].ns = now;
    return now;
}

uint64_t timer_ns_recent(void) {
    uint32_t me = smp_hart_index();
    return me < SMP_MAX_HARTS && recent[me].ns != 0 ? recent[me].ns : timer_ns();
}

uint64_t timer_ticks(void) {
    /* **This hart's** ticks, not every hart's added together. The total
     * would be four times the rate on four harts, so anything measuring
     * "ticks per second" against it would conclude the clock runs at 400 Hz
     * — and a tick count is read precisely to check the rate. */
    return per_hart[smp_hart_index()].ticks;
}

uint64_t timer_ticks_all_harts(void) {
    return timer.ticks;
}

uint64_t timer_ticks_of(uint32_t hart_index) {
    return hart_index < SMP_MAX_HARTS ? per_hart[hart_index].ticks : 0u;
}

uint32_t timer_hz(void) {
    return timer.hz;
}

uint64_t timer_frequency(void) {
    return timer.frequency;
}

void timer_continue_from(uint64_t ns) {
    uint64_t raw, want = counter_of_ns(ns);
    __asm__ volatile("rdtime %0" : "=r"(raw));
    counter_offset = want > raw ? want - raw : 0u;
}

uint64_t timer_counter_offset(void) {
    return counter_offset;
}
