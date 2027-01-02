#include "arch/riscv/trap.h"
#include "kernel/klock.h"

#include "arch/riscv/smp.h"
#include "arch/riscv/sbi.h"
#include "arch/riscv/spinlock.h"
#include "arch/riscv/timer.h"

static struct spinlock the_lock = SPINLOCK_INIT;

/* Which hart holds it, plus one so that 0 can mean "nobody" — hart 0 is a
 * real hart id here (it is the JH7110's monitor core, and on QEMU it is an
 * ordinary one), so a sentinel of 0 would be a hart's own id. */
static volatile uint64_t owner_plus_one;

bool klock_held(void) {
    return __atomic_load_n(&owner_plus_one, __ATOMIC_ACQUIRE) == smp_this_hart() + 1u;
}

/* Harts that were inside the kernel while another hart owned the lock.
 *
 * **The number every other theory rests on.** "Two harts cannot both be in
 * that function, because the lock prevents it" is the argument that
 * eliminated most of the §0 candidates, and nothing had ever checked the
 * lock itself — the existing counter beside it in `trap.c` counts trap
 * *frames*, which nest on one hart, so its reading of seven on four harts
 * says nothing either way.
 *
 * There are two ways the lock could fail to be exclusive, and this catches
 * both. The spinlock could hand two harts the same ticket, and
 * `klock_held` could answer **yes** on a hart that owns nothing — which it
 * decides by comparing the owner against `smp_this_hart`, so a hart that
 * misidentifies itself skips the lock entirely and returns `false` for
 * "somebody else took it", which the trap path reads as "I already hold
 * it". Checking at the moment of acquisition covers the pair: having just
 * won the spinlock, nobody else may be recorded as the owner. */
static uint32_t lock_breaches;

uint32_t klock_breaches(void) {
    return __atomic_load_n(&lock_breaches, __ATOMIC_RELAXED);
}

/* **What the lock actually costs**, which its roadmap entry asks for before
 * anybody splits it: "should wait until something is actually measured to
 * be blocked on it".
 *
 * Three numbers, and the third is the one that decides. Acquisitions say
 * how syscall-heavy the workload was. *Contended* acquisitions — ones that
 * had to wait at all — say how often four harts wanted the kernel at once.
 * And the cycles spent waiting say whether that mattered: a million
 * contended acquisitions that each waited twenty cycles is a lock nobody is
 * blocked on, and ten that each waited a millisecond is a lock that is the
 * whole problem. Counting only the first two would make every busy kernel
 * look contended.
 *
 * Relaxed atomics, and the cycle read is `rdcycle` on either side of the
 * wait: this is on the path it measures, so it has to cost almost nothing.
 * The numbers are per-machine rather than per-hart, which is the right
 * grain for "is the lock the ceiling" and the wrong one for "which hart is
 * starved" — that would need per-hart arrays and is not what is being
 * asked. */
static uint64_t held_cycles;
static uint64_t worst_held;
static uint64_t held_since[SMP_MAX_HARTS];
/* **Who held it that long.** The return address of whoever took the lock,
 * kept only for the worst hold so far — because "some critical section runs
 * for milliseconds" is a hypothesis and an address is a fact. Resolved with
 * `nm` against the image, which is how the long one gets a name instead of a
 * plausible story. */
static uint64_t worst_held_caller;
static void *taken_by[SMP_MAX_HARTS];
/* **What the holder was doing.** The caller's return address turned out to be
 * `trap_handle` for nearly every acquisition — the lock is taken at trap
 * entry, so the address says "a trap" and nothing more. The tag is set by
 * whoever knows: the trap cause, and for a syscall its number. That is the
 * difference between "some critical section is long" and knowing which. */
static uint64_t tag_now[SMP_MAX_HARTS];
static uint64_t worst_held_tag;
/* **Which syscall a hold belongs to**, kept across the hold: a syscall's tag
 * (`KLOCK_TAG_SYSCALL` + its number) is overwritten by later breadcrumbs, and a
 * syscall can let the lock go and take it back (an NVMe wait, `irqwait_poll`),
 * so the worst hold's own tag said only "returning to user" (`0x2035`). An
 * exception's tag (a cause below 16: the trap that starts a syscall) clears
 * it; an interrupt's does not, since one can arrive inside a syscall's
 * unlocked window. `/proc/klock` reports it as the worst hold's syscall. */
static uint64_t hold_syscall[SMP_MAX_HARTS];
static uint64_t worst_held_syscall;

/* **The worst hold's trail**: the last `TRAIL` tags set during each hold,
 * kept per hart and copied when a hold becomes the worst. One tag says where a
 * hold ended; the trail says what it went through (a syscall, the resume of a
 * thread, a fault step, a disk wait) — the question a 190 ms hold taken after
 * an NVMe completion left open (docs/STABILITY.md K2). */
#define TRAIL 8u
static uint64_t trail[SMP_MAX_HARTS][TRAIL];
static uint32_t trail_len[SMP_MAX_HARTS];
static uint64_t worst_trail[TRAIL];
static uint32_t worst_trail_len;

static uint64_t first_tag[SMP_MAX_HARTS]; /* a hold's first tag: what it was taken for */
static uint64_t trail_cycle[SMP_MAX_HARTS][TRAIL]; /* when each tag of the trail was set */

/* **Where inside the holds the time goes** (`/proc/klockphases`, counted
 * with the sites): the cycles from one tag to the next, or to the hold's end,
 * are the earlier tag's. A tag that carries a thread's id or a progress count
 * is counted as its kind. Written under the lock. */
#define PHASES 512u /* 96 filled under a browser, and a third of all time read "everything else" */
static struct klock_phase phases[PHASES];
static uint64_t phase_tag[SMP_MAX_HARTS];   /* the tag the holder is in; 0: none set yet in this hold */
static uint64_t phase_since[SMP_MAX_HARTS]; /* when it was set (the hold's start for none) */
static bool counting_sites;

static uint64_t kind_of(uint64_t tag) {
    if (tag >= 0x30000000u && tag < 0x40000000u) {
        return tag & 0xff000000u; /* a resume step, less the thread's id */
    }
    return tag >= KLOCK_TAG_STEP + 0x100000u && tag < 0x30000000u ? KLOCK_TAG_STEP + 0x100000u : tag;
}

/* Ends the phase the holder is in, at `now`, and starts `next`. */
static void end_the_phase(uint32_t me, uint64_t now, uint64_t next) {
    uint64_t kind = kind_of(phase_tag[me]);
    uint32_t i = 0;
    while (i + 1u < PHASES && phases[i].count != 0 && phases[i].tag != kind) {
        i++;
    }
    phases[i].tag = phases[i].count != 0 && phases[i].tag != kind ? ~0ull : kind; /* the last slot: everything else */
    phases[i].count++;
    phases[i].cycles += now - phase_since[me];
    phase_tag[me] = next;
    phase_since[me] = now;
}

bool klock_phase(uint32_t i, struct klock_phase *out) {
    if (i >= PHASES || phases[i].count == 0) {
        return false;
    }
    *out = phases[i];
    return true;
}

static void add_to_trail(uint32_t me, uint64_t what) {
    if (trail_len[me] == 0u) {
        first_tag[me] = what;
    }
    __asm__ volatile("rdcycle %0" : "=r"(trail_cycle[me][trail_len[me] % TRAIL]));
    if (counting_sites && phase_since[me] != 0) {
        end_the_phase(me, trail_cycle[me][trail_len[me] % TRAIL], what);
    }
    trail[me][trail_len[me] % TRAIL] = what;
    trail_len[me]++;
}

/* Copies the hart's trail, oldest first, as the worst hold's. */
static void keep_worst_trail(uint32_t me) {
    uint32_t n = trail_len[me] < TRAIL ? trail_len[me] : TRAIL;
    uint32_t first = trail_len[me] - n;
    for (uint32_t i = 0; i < n; i++) {
        worst_trail[i] = trail[me][(first + i) % TRAIL];
    }
    worst_trail_len = n;
}

uint32_t klock_worst_trail(uint64_t out[], uint32_t cap) {
    uint32_t n = worst_trail_len < cap ? worst_trail_len : cap;
    for (uint32_t i = 0; i < n; i++) {
        out[i] = worst_trail[i];
    }
    return n;
}

static void note_the_syscall(uint32_t me, uint64_t what) {
    if (what >= KLOCK_TAG_SYSCALL && what < KLOCK_TAG_STEP) {
        hold_syscall[me] = what - KLOCK_TAG_SYSCALL;
    } else if (what < 16u) {
        hold_syscall[me] = ~0ull; /* a trap that is not (yet) a syscall */
    }
}

void klock_let_others_in(void) {
    uint64_t call, doing;
    if (!klock_held()) {
        return;
    }
    call = klock_hold_syscall_now();
    doing = klock_tag_now();
    klock_exit(true);
    (void)klock_enter(); /* the ticket lock: the harts that waited go first */
    if (call != ~0ull) {
        klock_tag(KLOCK_TAG_SYSCALL + call);
    }
    if (doing != 0 && doing != KLOCK_TAG_SYSCALL + call) {
        klock_tag(doing); /* the step it was in goes on */
    }
}

uint64_t klock_hold_syscall_now(void) {
    uint32_t me = smp_hart_index();
    return me < SMP_MAX_HARTS ? hold_syscall[me] : ~0ull;
}

uint64_t klock_worst_syscall(void) {
    return __atomic_load_n(&worst_held_syscall, __ATOMIC_RELAXED);
}
/* **The same, since the loaded program started** (`klock_mark_program`).
 * A boot holds the lock for its own one-off reasons — a DHCP lease printed
 * from the GMAC's interrupt was the worst hold of every run — and those
 * hid what the program itself waits behind. */
static uint64_t mark_worst, mark_caller, mark_tag;

static uint64_t acquisitions;
static uint64_t contended;
static uint64_t wait_cycles;
static uint64_t worst_wait;

void klock_contention(uint64_t *acquires, uint64_t *waited, uint64_t *cycles, uint64_t *worst) {
    *acquires = __atomic_load_n(&acquisitions, __ATOMIC_RELAXED);
    *waited = __atomic_load_n(&contended, __ATOMIC_RELAXED);
    *cycles = __atomic_load_n(&wait_cycles, __ATOMIC_RELAXED);
    *worst = __atomic_load_n(&worst_wait, __ATOMIC_RELAXED);
}

/* The hart index of the holder, beside `owner_plus_one` (a hart id), so a
 * waiter can read the holder's per-hart `tag_now` and `taken_by`. */
static volatile uint32_t owner_index = SMP_MAX_HARTS;

/* How long a waiter spins before it says who it is waiting for: 2 s, far
 * past the longest hold ever measured (a console line, a polled transfer). */
#define KLOCK_STUCK_NS 2000000000ull

/* The same in cycles of the fastest clock (1.5 GHz; longer when the governor
 * runs slower, which only makes the report later). **The wait measures
 * itself with the cycle counter, never the timer**: reading the timer is a
 * trap into the firmware on this machine, and three harts spinning for the
 * lock made three million of them a second (2026-12-24). */
#define KLOCK_STUCK_CYCLES 3000000000ull

static uint64_t cycles_now(void) {
    uint64_t now;
    __asm__ volatile("rdcycle %0" : "=r"(now));
    return now;
}

/* 0.5 ms at 1.5 GHz: several times what an ordinary call holds the lock for. */
#define KLOCK_LONG_ENOUGH_CYCLES 750000ull

void klock_let_others_in_when_long(void) {
    uint32_t me = smp_hart_index();
    if (me < SMP_MAX_HARTS && klock_held() && cycles_now() - held_since[me] > KLOCK_LONG_ENOUGH_CYCLES) {
        klock_let_others_in();
    }
}

/* Where the stuck report goes: the UART's raw writer once the board installs
 * it (`klock_set_raw_putc`), the firmware's console until then. */
static void (*raw_putc)(char);

void klock_set_raw_putc(void (*putc)(char)) {
    raw_putc = putc;
}

static bool (*debugger_asked)(void);
static void (*debugger_stuck)(void);
static void (*while_waiting)(void);

void klock_set_waiting_hook(void (*hook)(void)) {
    while_waiting = hook;
}

void klock_set_debugger(bool (*asked)(void), void (*stuck)(void)) {
    debugger_stuck = stuck;
    debugger_asked = asked;
}

static bool look_for_the_debugger(void) {
    return debugger_asked != NULL && debugger_asked();
}

static void (*holder_detail)(uint32_t, uint64_t[5]);

void klock_set_holder_detail(void (*fill)(uint32_t hart_index, uint64_t out[5])) {
    holder_detail = fill;
}

static void raw_puts(const char *s) {
    while (*s != '\0') {
        if (raw_putc != NULL) {
            raw_putc(*s++);
        } else {
            sbi_console_putchar(*s++);
        }
    }
}

static void raw_hex(uint64_t v) {
    char out[17];
    for (int i = 15; i >= 0; i--) {
        out[i] = "0123456789abcdef"[v & 0xfu];
        v >>= 4;
    }
    out[16] = '\0';
    raw_puts(out);
}

/* **The kernel lock held for seconds**: said once per wait, straight to the
 * SBI console — `kprintf` may need the very lock being waited for. Names the
 * holder's hart, what it was doing (`klock_tag`: a syscall is 0x1000 + its
 * number) and where it took the lock. */
/* The scheduler's account of the holder (`klock_set_holder_detail`): the
 * tag says *that* hart resumed a thread; this says *where into*, which is
 * the question a resumed thread that never gives the lock back leaves
 * (2026-12-16: `0x3000002e` and nothing after it, `docs/STABILITY.md` K1). */
static void report_holder_detail(uint32_t at) {
    uint64_t d[5] = {0};
    if (holder_detail == NULL || at >= SMP_MAX_HARTS) {
        return;
    }
    uint64_t trap[3];
    holder_detail(at, d);
    trap_last(at, trap);
    raw_puts("\r\n  holder: tid ");
    raw_hex(d[0]);
    raw_puts(" resumed into ");
    raw_hex(d[1]);
    raw_puts(" state ");
    raw_hex(d[2]);
    raw_puts(" waited on ");
    raw_hex(d[3]);
    raw_puts("\r\n  holder: pid+zombie ");
    raw_hex(d[4]);
    raw_puts(" last trap scause ");
    raw_hex(trap[0]);
    raw_puts(" sepc ");
    raw_hex(trap[1]);
    raw_puts(" stval ");
    raw_hex(trap[2]);
}

static uint32_t stuck_reports; /* three in all */
static bool stuck_printing;    /* one hart at a time */

static void report_stuck_holder(void) {
    uint32_t at = owner_index;
    if (__atomic_exchange_n(&stuck_printing, true, __ATOMIC_ACQUIRE)) {
        return; /* another hart is saying it: interleaved bytes say nothing */
    }
    if (__atomic_fetch_add(&stuck_reports, 1u, __ATOMIC_ACQ_REL) >= 3u) {
        __atomic_store_n(&stuck_printing, false, __ATOMIC_RELEASE);
        return;
    }
    raw_puts("\r\nKLOCK STUCK: hart ");
    raw_hex(smp_this_hart());
    raw_puts(" waits; holder hart+1 ");
    raw_hex(owner_plus_one);
    if (at < SMP_MAX_HARTS) {
        raw_puts(" tag ");
        raw_hex(tag_now[at]);
        raw_puts(" taken at ");
        raw_hex((uint64_t)(uintptr_t)taken_by[at]);
    }
    if (at < SMP_MAX_HARTS) {
        raw_puts(" hook ");
        raw_hex(timer_hook_running(at));
    }
    raw_puts("\r\n  tags:");
    for (uint32_t i = 0; i < SMP_MAX_HARTS; i++) {
        raw_puts(" ");
        raw_hex(tag_now[i]);
    }
    report_holder_detail(at);
    raw_puts("\r\n");
    __atomic_store_n(&stuck_printing, false, __ATOMIC_RELEASE);
}

/* A line on the raw console from another lock's stuck waiter (the scheduler's): the label and its
 * numbers in hex. One hart at a time, as the report above; any number of them. */
void klock_raw_report(const char *label, const uint64_t *values, uint32_t count) {
    if (__atomic_exchange_n(&stuck_printing, true, __ATOMIC_ACQUIRE)) {
        return;
    }
    raw_puts("\r\n");
    raw_puts(label);
    for (uint32_t i = 0; i < count; i++) {
        raw_puts(" ");
        raw_hex(values[i]);
    }
    raw_puts("\r\n");
    __atomic_store_n(&stuck_printing, false, __ATOMIC_RELEASE);
}

/* **The order of the two locks, checked where it would hurt**: the kernel lock first, the
 * scheduler's inside it. A hart that begins to wait for the kernel lock while it holds the
 * scheduler's is one half of a deadlock (the holder of the kernel lock may be waiting for the
 * scheduler's): counted, and said on the raw console the first three times, before the wait. The
 * first boot with the scheduler's lock stopped this way, in silence. */
static bool (*holds_an_inner_lock)(void);
static uint32_t order_breaches;

void klock_set_inner_lock_check(bool (*holds)(void)) {
    holds_an_inner_lock = holds;
}

uint32_t klock_order_breaches(void) {
    return __atomic_load_n(&order_breaches, __ATOMIC_RELAXED);
}

static void note_a_wait_out_of_order(void) {
    uint64_t v[2];
    if (holds_an_inner_lock == NULL || !holds_an_inner_lock()) {
        return;
    }
    if (__atomic_fetch_add(&order_breaches, 1u, __ATOMIC_RELAXED) >= 3u) {
        return;
    }
    v[0] = smp_this_hart();
    v[1] = (uint64_t)(uintptr_t)__builtin_return_address(0);
    klock_raw_report("LOCK ORDER: a hart waits for the kernel lock holding the scheduler's; hart, from:", v, 2);
}

/* `spin_lock_counting`, with the stuck report: a ticket taken, then the wait,
 * watched against the clock. Uncontended, it is one load and no clock read. */
static void spin_lock_reporting(uint64_t *waited_cycles) {
    uint32_t ticket = __atomic_fetch_add(&the_lock.next, 1u, __ATOMIC_ACQUIRE);
    uint64_t began, ended, since;
    bool said = false;
    *waited_cycles = 0;
    if (__atomic_load_n(&the_lock.serving, __ATOMIC_ACQUIRE) == ticket) {
        return;
    }
    note_a_wait_out_of_order();
    __asm__ volatile("rdcycle %0" : "=r"(began));
    since = began;
    while (__atomic_load_n(&the_lock.serving, __ATOMIC_ACQUIRE) != ticket) {
        if (!said && cycles_now() - since > KLOCK_STUCK_CYCLES) {
            said = true;
            report_stuck_holder();
        }
        if (look_for_the_debugger()) {
            since = cycles_now();
        }
        if (said && debugger_stuck != NULL) {
            debugger_stuck();
        }
        if (while_waiting != NULL) {
            while_waiting();
        }
    }
    __asm__ volatile("rdcycle %0" : "=r"(ended));
    *waited_cycles = ended - began;
}

/* **A lock that goes with this one** (plan K4.3, step 4b): taken right after the kernel lock and given right
 * before it, at every take and give there is. The address spaces' locks use it: a thread that holds the kernel
 * lock holds its own process's lock too, so that the one path that takes only the process's lock (a simple page
 * fault) is kept out of everything the kernel lock's holders do to that process. NULL: none. */
static void (*companion_take)(void);
static void (*companion_give)(void);

void klock_set_companion(void (*take)(void), void (*give)(void)) {
    companion_take = take;
    companion_give = give;
}

bool klock_enter(void) {
    uint64_t was;
    uint64_t began = 0; /* cycles waited, which `spin_lock_counting` fills */
    if (klock_held()) {
        return false;
    }
    trap_cost_point(1);
    (void)look_for_the_debugger();
    __atomic_add_fetch(&acquisitions, 1u, __ATOMIC_RELAXED);
    /* **Asked before waiting**, so that an uncontended acquisition pays one
     * load and no clock read at all — which is the case that has to stay
     * cheap, because it is nearly all of them. */
    spin_lock_reporting(&began);
    trap_cost_point(2);
    if (began != 0u) {
        __atomic_add_fetch(&contended, 1u, __ATOMIC_RELAXED);
        __atomic_add_fetch(&wait_cycles, began, __ATOMIC_RELAXED);
        if (began > __atomic_load_n(&worst_wait, __ATOMIC_RELAXED)) {
            __atomic_store_n(&worst_wait, began, __ATOMIC_RELAXED);
        }
    }
    {
        uint32_t me = smp_hart_index();
        if (me < SMP_MAX_HARTS) {
            __asm__ volatile("rdcycle %0" : "=r"(held_since[me]));
            taken_by[me] = __builtin_return_address(0);
            trail_len[me] = 0; /* a new hold starts its own trail */
            first_tag[me] = 0;
            hold_syscall[me] = ~0ull; /* until the hold says which call it is */
            phase_tag[me] = 0;
            phase_since[me] = held_since[me];
        }
        owner_index = me;
    }
    was = __atomic_exchange_n(&owner_plus_one, smp_this_hart() + 1u, __ATOMIC_ACQ_REL);
    if (was != 0u) {
        __atomic_add_fetch(&lock_breaches, 1u, __ATOMIC_RELAXED);
    }
    trap_cost_point(3);
    if (companion_take != NULL) {
        companion_take();
    }
    trap_cost_point(4);
    return true;
}

/* **How long the lock is held**, which is the other half of the question.
 *
 * Wait time says the lock is contended; hold time says *why*. A hart cannot
 * wait longer than somebody else held, so a worst wait of several
 * milliseconds is not evidence about syscall throughput at all — it is
 * evidence that some critical section runs for milliseconds, and on this
 * kernel the candidates are the polled ones: a disk transfer, a console
 * write to a 115200-baud UART. Splitting the lock would not shorten them.
 *
 * Kept per machine and sampled on release, so an uncontended acquisition
 * pays one clock read on each side. */
void klock_held_times(uint64_t *total, uint64_t *worst) {
    *total = __atomic_load_n(&held_cycles, __ATOMIC_RELAXED);
    *worst = __atomic_load_n(&worst_held, __ATOMIC_RELAXED);
}

uint64_t klock_worst_caller(void) {
    return __atomic_load_n(&worst_held_caller, __ATOMIC_RELAXED);
}

void klock_mark_program(void) {
    __atomic_store_n(&mark_worst, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&mark_caller, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&mark_tag, 0u, __ATOMIC_RELAXED);
}

void klock_worst_since_mark(uint64_t *cycles, uint64_t *caller, uint64_t *tag) {
    *cycles = __atomic_load_n(&mark_worst, __ATOMIC_RELAXED);
    *caller = __atomic_load_n(&mark_caller, __ATOMIC_RELAXED);
    *tag = __atomic_load_n(&mark_tag, __ATOMIC_RELAXED);
}

void klock_note_waiter(uint64_t caller) {
    uint32_t me = smp_hart_index();
    if (counting_sites && me < SMP_MAX_HARTS && klock_held()) {
        add_to_trail(me, caller);
    }
}

void klock_tag(uint64_t what) {
    uint32_t me = smp_hart_index();
    if (me < SMP_MAX_HARTS) {
        __atomic_store_n(&tag_now[me], what, __ATOMIC_RELAXED);
        note_the_syscall(me, what);
        add_to_trail(me, what);
    }
}

uint64_t klock_tag_now(void) {
    uint32_t me = smp_hart_index();
    return me < SMP_MAX_HARTS ? __atomic_load_n(&tag_now[me], __ATOMIC_RELAXED) : 0u;
}

uint64_t klock_worst_tag(void) {
    return __atomic_load_n(&worst_held_tag, __ATOMIC_RELAXED);
}

/* Called with the lock still held, so the three stores are one record. */
static void note_if_longest_since_mark(uint64_t took_cycles, uint32_t me) {
    if (took_cycles <= __atomic_load_n(&mark_worst, __ATOMIC_RELAXED) || me >= SMP_MAX_HARTS) {
        return;
    }
    __atomic_store_n(&mark_worst, took_cycles, __ATOMIC_RELAXED);
    __atomic_store_n(&mark_caller, (uint64_t)(uintptr_t)taken_by[me], __ATOMIC_RELAXED);
    __atomic_store_n(&mark_tag, tag_now[me], __ATOMIC_RELAXED);
}

/* Holds by where the lock was taken and the hold's first tag (the trap cause
 * or the call it was taken for; 0: none was set): how
 * often and for how long (`/proc/klocksites`). Written by the holder before
 * it lets go, so under the lock. A site past the table is counted in the
 * last slot, whose caller then reads 0. */
#define SITES 96u
static struct klock_site sites[SITES];
/* `counting_sites` (above): `minikern.klocksites`, a search on every release, so off by default. */

/* The last holds over `LONG_CYCLES` (5 ms at 1.5 GHz): `/proc/klocklong`. */
#define LONG_HOLDS 16u
#define LONG_CYCLES 7500000ull
static struct klock_long longs[LONG_HOLDS];
static uint32_t longs_next;

static void keep_a_long_hold(uint32_t me, uint64_t cycles) {
    struct klock_long *l = &longs[longs_next++ % LONG_HOLDS];
    uint32_t n = trail_len[me] < TRAIL ? trail_len[me] : TRAIL;
    uint32_t first = trail_len[me] - n;
    l->caller = (uint64_t)(uintptr_t)taken_by[me];
    l->syscall = hold_syscall[me];
    l->cycles = cycles;
    l->tags = n < KLOCK_LONG_TAGS ? n : KLOCK_LONG_TAGS;
    for (uint32_t i = 0; i < l->tags; i++) {
        l->tag[i] = trail[me][(first + i) % TRAIL];
        l->at[i] = trail_cycle[me][(first + i) % TRAIL] - held_since[me];
    }
}

bool klock_long_hold(uint32_t i, struct klock_long *out) {
    if (i >= LONG_HOLDS || i >= longs_next) {
        return false;
    }
    *out = longs[(longs_next - 1u - i) % LONG_HOLDS];
    return true;
}

void klock_count_sites(bool on) {
    counting_sites = on;
}

void klock_forget_sites(void) {
    for (uint32_t i = 0; i < PHASES; i++) {
        phases[i] = (struct klock_phase){0};
    }
    for (uint32_t i = 0; i < SITES; i++) {
        sites[i] = (struct klock_site){0};
    }
    longs_next = 0; /* and the long holds: a count starts again whole */
}

static void count_the_site(uint64_t caller, uint64_t tag, uint64_t cycles) {
    uint32_t i = 0;
    while (i < SITES - 1u && sites[i].count != 0u && (sites[i].caller != caller || sites[i].tag != tag)) {
        i++;
    }
    if (sites[i].count == 0u) {
        sites[i].caller = i < SITES - 1u ? caller : 0u;
        sites[i].tag = i < SITES - 1u ? tag : 0u;
    }
    sites[i].count++;
    sites[i].cycles += cycles;
    sites[i].max_cycles = cycles > sites[i].max_cycles ? cycles : sites[i].max_cycles;
}

bool klock_site(uint32_t i, struct klock_site *out) {
    if (i >= SITES || sites[i].count == 0u) {
        return false;
    }
    *out = sites[i];
    return true;
}

/* The longest hold so far: its length, where it was taken, its tag, call and
 * trail. */
static void note_if_the_worst(uint32_t me, uint64_t took_cycles) {
    if (took_cycles <= __atomic_load_n(&worst_held, __ATOMIC_RELAXED)) {
        return;
    }
    __atomic_store_n(&worst_held, took_cycles, __ATOMIC_RELAXED);
    __atomic_store_n(&worst_held_caller, (uint64_t)(uintptr_t)(me < SMP_MAX_HARTS ? taken_by[me] : 0),
                     __ATOMIC_RELAXED);
    __atomic_store_n(&worst_held_tag, me < SMP_MAX_HARTS ? tag_now[me] : 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&worst_held_syscall, me < SMP_MAX_HARTS ? hold_syscall[me] : ~0ull, __ATOMIC_RELAXED);
    if (me < SMP_MAX_HARTS) {
        keep_worst_trail(me);
    }
}

/* What a hold that ends is counted in: the total, the worst, the longest
 * since the mark, and (`minikern.klocksites`) its site and the long holds. */
static void account_the_hold(uint32_t me, uint64_t took_cycles) {
    __atomic_add_fetch(&held_cycles, took_cycles, __ATOMIC_RELAXED);
    note_if_the_worst(me, took_cycles);
    note_if_longest_since_mark(took_cycles, me);
    if (!counting_sites || me >= SMP_MAX_HARTS) {
        return;
    }
    if (took_cycles > LONG_CYCLES) {
        keep_a_long_hold(me, took_cycles);
    }
    end_the_phase(me, held_since[me] + took_cycles, 0);
    count_the_site((uint64_t)(uintptr_t)taken_by[me],
                   hold_syscall[me] != ~0ull ? KLOCK_TAG_SYSCALL + hold_syscall[me] : first_tag[me], took_cycles);
}

void klock_exit(bool took) {
    if (!took) {
        return;
    }
    {
        uint32_t me = smp_hart_index();
        uint64_t since = me < SMP_MAX_HARTS ? held_since[me] : 0u;
        if (since != 0u) {
            uint64_t now;
            __asm__ volatile("rdcycle %0" : "=r"(now));
            if (counting_sites && now - since > LONG_CYCLES) {
                /* **A long hold's trail ends with where it was let go**: the tags say what the holder
                 * was doing, and when none was set between the taking and the giving (a 14.8 ms hold
                 * after an area's flush, 2026-12-29) the place it ended is all there is to go by. */
                add_to_trail(me, (uint64_t)(uintptr_t)__builtin_return_address(0));
            }
            account_the_hold(me, now - since);
        }
    }
    trap_cost_point(20);
    if (companion_give != NULL) {
        companion_give();
    }
    trap_cost_point(21);
    __atomic_store_n(&owner_plus_one, 0u, __ATOMIC_RELEASE);
    spin_unlock(&the_lock);
}

void klock_state(uint32_t *next, uint32_t *serving, uint64_t *owner) {
    *next = __atomic_load_n(&the_lock.next, __ATOMIC_RELAXED);
    *serving = __atomic_load_n(&the_lock.serving, __ATOMIC_RELAXED);
    *owner = __atomic_load_n(&owner_plus_one, __ATOMIC_RELAXED);
}

/* What an idle hart pays to have the lock back after its wait, whether or not it then finds a thread
 * (plan K4.2, stage 2c: the figure that step is to remove). */
static uint64_t idle_retakes, idle_retake_cycles;

void klock_idle_wait(void) {
    bool held = klock_held();
    klock_exit(held);
    /* Interrupts on only here, and only around the wait itself. The tick is
     * what wakes this: a hart with nothing to do must still take its timer
     * interrupt, or it would sleep through the moment work appeared. */
    trap_wait_for_interrupt();
    if (held) {
        klock_retake_after_idle();
    }
}

void klock_retake_after_idle(void) {
    uint64_t began = cycles_now();
    (void)klock_enter();
    idle_retakes++;
    idle_retake_cycles += cycles_now() - began; /* under the lock: the count is the holder's */
}

void klock_idle_retakes(uint64_t *times, uint64_t *cycles) {
    *times = idle_retakes;
    *cycles = idle_retake_cycles;
}
