#include "kernel/irqwait.h"

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/rwlock.h"
#include "kernel/irq.h"
#include "kernel/klock.h"

/* The scheduler's sleep and wake, given rather than called: see
 * `irqwait_set_sleeper`. NULL until the kernel has a scheduler, which is
 * correct for the boot path and is why a wait has a `wfi` fallback. */
static int (*sleeper_wait)(const void *chan, uint64_t deadline_ns);
static void (*hold_counter)(int32_t delta);

void irqwait_set_hold_counter(void (*count)(int32_t delta)) {
    hold_counter = count;
}

/* The running thread starts (+1) or stops (-1) holding a device or a lock. */
static void count_hold(int32_t delta) {
    if (hold_counter != NULL) {
        hold_counter(delta);
    }
}
static uint32_t (*sleeper_wake)(const void *chan, uint32_t max);

/* The scheduler's wait in three steps (plan K4.2, stage 2b), for the sleep port: begin before the
 * caller's last look, block (at once when a wake came since), cancel when the look found nothing
 * to wait for. Absent until installed: the port then waits in one step, as before. */
static struct irqwait_stepwise stepwise;

void irqwait_set_stepwise(struct irqwait_stepwise steps) {
    stepwise = steps;
}

void irqwait_set_sleeper(int (*wait)(const void *chan, uint64_t deadline_ns),
                         uint32_t (*wake)(const void *chan, uint32_t max)) {
    sleeper_wait = wait;
    sleeper_wake = wake;
}

static uint64_t woken_count;
static uint64_t timeout_count;
static uint64_t polled_count; /* `irqwait_poll` waits that had to spin */

/* The handler's own view of a wait. The status reader is kept here rather
 * than in the public struct because nothing outside needs to call it, and a
 * function pointer a driver can reach is a function pointer a driver will
 * call at the wrong time. */
struct armed {
    struct irqwait *w;
    uint32_t (*read_status)(void);
};

/* One slot per source this kernel actually uses. A fixed table rather than
 * an allocation: arming happens at probe, the count is small and known, and
 * a handler that outlived its driver would be an interrupt into freed
 * memory. */
#define IRQWAIT_SLOTS 8u
static struct armed slots[IRQWAIT_SLOTS];
static uint32_t slots_used;

static void on_interrupt(void *self) {
    struct armed *a = self;
    if (a->read_status != NULL) {
        a->w->status = a->read_status();
    }
    a->w->fired = 1u;
    /* **Woken by channel, and the channel is the wait itself.** Two drivers
     * waiting at once are two addresses, so a completion cannot wake the
     * wrong one — which with a shared channel would show up as a transfer
     * returning somebody else's data. */
    if (sleeper_wake != NULL) {
        (void)sleeper_wake(a->w, 1u);
    }
}

int irqwait_arm(struct irqwait *w, const char *name, uint32_t source,
                uint32_t (*read_status)(void)) {
    struct irq_handler h;
    int rc;
    if (w == NULL || source == 0u) {
        return KERR_INVAL;
    }
    if (slots_used == IRQWAIT_SLOTS) {
        return KERR_NOMEM;
    }
    slots[slots_used] = (struct armed){.w = w, .read_status = read_status};
    h.handle = on_interrupt;
    h.self = &slots[slots_used];
    h.name = name;
    rc = irq_register(source, &h);
    if (rc != KERR_OK) {
        return rc;
    }
    slots_used++;
    w->source = source;
    w->fired = 0;
    w->status = 0;
    w->armed = true;
    return KERR_OK;
}

void irqwait_rearm(struct irqwait *w) {
    if (w != NULL) {
        w->fired = 0;
        w->status = 0;
    }
}

static bool said_which_way;
static bool said_what_the_sleeper_did;
static bool said_how_the_spin_ended;

/* **One boot's worth of self-report, because a wait may not terminate.** A
 * command whose interrupt never arrives must be reported inside the timeout,
 * and a caller's own report after the wait never prints. Every branch of the
 * wait ends in a return or a bounded spin, so the fault is in which branch is
 * taken — which depends on whether the caller is a thread and cannot be read
 * off the source. Guarded to one line so it cannot flood. */
static void say_which_way(uint64_t timeout_ns) {
    if (!said_which_way) {
        said_which_way = true;
        kprintf("irqwait: waiting, sleeper %s, deadline in %llu ms\n",
                sleeper_wait != NULL ? "installed" : "absent",
                (unsigned long long)(timeout_ns / 1000000ull));
    }
}

/* Sleeps until the interrupt or `deadline` when a thread owns this hart.
 * False when there is no thread to sleep (the sleeper says `KERR_INVAL`), and
 * the caller must spin instead. */
static bool slept_until(struct irqwait *w, uint64_t deadline) {
    int slept;
    if (sleeper_wait == NULL) {
        return false;
    }
    slept = sleeper_wait(w, deadline);
    if (!said_what_the_sleeper_did) {
        said_what_the_sleeper_did = true;
        kprintf("irqwait: the sleeper returned %d\n", slept);
    }
    return slept != KERR_INVAL;
}

/* **Watches the flag with the kernel lock let go**, for a caller that is not
 * a thread. Not `wfi`, which is what the first version did and why the board
 * stopped at the first transfer: `wfi` returns when *some* interrupt arrives,
 * and the deadline is tested only between waits — so a `wfi` for an interrupt
 * that never comes is a hang the timeout cannot catch, and at boot no tick
 * rescues it. Spinning with the lock released is not a power win and is not
 * claimed as one; it is a *concurrency* win — a driver that spins with the
 * lock held stops every other hart for the length of a transfer. Interrupts
 * stay on so the handler can set the flag. */
static void spin_unlocked_until(bool (*done)(const void *ctx), const void *ctx, uint64_t deadline) {
    bool held = klock_held();
    uint64_t call = klock_hold_syscall_now();
    klock_exit(held);
    __asm__ volatile("csrsi sstatus, 2" : : : "memory");
    while (!done(ctx) && timer_ns() < deadline) {
        /* Nothing: the device (or its handler) is what ends this. */
    }
    __asm__ volatile("csrci sstatus, 2" : : : "memory");
    if (held) {
        (void)klock_enter();
        if (call != ~0ull) {
            klock_tag(KLOCK_TAG_SYSCALL + call); /* the hold after the wait is still the call's */
        }
    }
}

static bool flag_fired(const void *ctx) {
    return ((const struct irqwait *)ctx)->fired != 0u;
}

bool irqwait_poll(bool (*done)(const void *ctx), const void *ctx, uint64_t timeout_ns) {
    if (!done(ctx)) {
        polled_count++;
        spin_unlocked_until(done, ctx, timer_ns() + timeout_ns);
    }
    return done(ctx);
}

uint64_t irqwait_polled_count(void) {
    return polled_count;
}

static void spin_with_lock_released(struct irqwait *w, uint64_t deadline) {
    spin_unlocked_until(flag_fired, w, deadline);
    if (!said_how_the_spin_ended) {
        said_how_the_spin_ended = true;
        kprintf("irqwait: the spin ended %s\n",
                w->fired != 0u ? "on the handler" : "on the deadline");
    }
}

/* **The flag is checked before waiting at all**, because the device may have
 * finished between being started and being waited for: a wait that slept
 * regardless would spend the whole timeout on an interrupt that had already
 * arrived, and look like hardware that never answers. */
int irqwait_wait(struct irqwait *w, uint64_t timeout_ns) {
    uint64_t deadline;
    if (w == NULL || !w->armed) {
        return KERR_INVAL;
    }
    if (w->fired != 0u) {
        woken_count++;
        return KERR_OK;
    }
    deadline = timer_ns() + timeout_ns;
    say_which_way(timeout_ns);
    while (w->fired == 0u) {
        if (timer_ns() >= deadline) {
            timeout_count++;
            return KERR_TIMEDOUT;
        }
        if (!slept_until(w, deadline)) {
            spin_with_lock_released(w, deadline);
        }
    }
    woken_count++;
    return KERR_OK;
}

void irqwait_counts(uint64_t *woken, uint64_t *timed_out) {
    *woken = woken_count;
    *timed_out = timeout_count;
}

/* How long one wait for a busy device lasts before it looks again: the
 * holder's give wakes it sooner; the bound is for a give that found no
 * sleeper to wake. */
#define DEVICE_RECHECK_NS 2000000ull

/* Lets the lock go and watches `busy` until it clears or `deadline` —
 * the path for a caller that is not a thread (no sleeper, or boot). */
static void watch_with_lock_released(const struct irqwait_device *d, uint64_t deadline) {
    bool held = klock_held();
    klock_exit(held);
    while (d->busy && timer_ns() < deadline) {
        /* Nothing: the holder's give is what ends this. */
    }
    if (held) {
        (void)klock_enter();
    }
}

void irqwait_device_take(struct irqwait_device *d) {
    if (d->busy) {
        d->waited++;
        (void)__atomic_add_fetch(&d->sleepers, 1u, __ATOMIC_ACQ_REL); /* before the look that decides the wait */
        while (d->busy) {
            uint64_t deadline = timer_ns() + DEVICE_RECHECK_NS;
            if (sleeper_wait == NULL || sleeper_wait(d, deadline) == KERR_INVAL) {
                watch_with_lock_released(d, deadline);
            }
        }
        (void)__atomic_sub_fetch(&d->sleepers, 1u, __ATOMIC_ACQ_REL);
    }
    d->busy = true;
    count_hold(1);
}

/* **A give wakes only when somebody waits** (2027-01-02): every block the cache hands out is a take and a
 * give of its device lock, some forty for a file made, and each give went into the scheduler to wake
 * nobody (the search of its sleepers under its lock). A waiter says it waits before it looks at `busy`
 * for the last time, so a give that clears `busy` after that sees it. */
void irqwait_device_give(struct irqwait_device *d) {
    d->busy = false;
    count_hold(-1);
    if (sleeper_wake != NULL && __atomic_load_n(&d->sleepers, __ATOMIC_ACQUIRE) != 0u) {
        (void)sleeper_wake(d, 1);
    }
}

/* A take may wait, so every caller is ready for the kernel lock to go here:
 * one that has held it long lets the other harts have it (klock.h). */
static void port_take(void *self) {
    klock_let_others_in_when_long();
    irqwait_device_take(self);
}

static void port_give(void *self) {
    irqwait_device_give(self);
}

/* Nobody holds it: asked under the kernel lock, so until the asker waits nobody else can take it. Others
 * are let in first when the asker has held the kernel lock long, as a take does (what never takes would
 * otherwise never let the lock go), and the answer is read after that. */
static bool port_idle(void *self) {
    const struct irqwait_device *d = self;
    klock_let_others_in_when_long();
    return klock_held() && !d->busy;
}

struct exclusion_port irqwait_device_port(struct irqwait_device *d) {
    return (struct exclusion_port){.take = port_take, .give = port_give, .self = d, .idle = port_idle};
}

/* Lets the kernel lock go until `deadline` — the wait of a caller that is
 * not a thread (the boot path), which has nothing to sleep and nobody to
 * contend with but another hart. */
static void pause_with_lock_released(uint64_t deadline) {
    bool held = klock_held();
    klock_exit(held);
    while (timer_ns() < deadline) {
        /* Nothing: the deadline is the whole of this wait. */
    }
    if (held) {
        (void)klock_enter();
    }
}

/* One bounded wait on `chan`: slept when a thread can, otherwise the lock let
 * go for the same interval; the caller (core/rwlock.c) looks again. */
static void sleep_port_wait(void *self, const void *chan) {
    uint64_t deadline = timer_ns() + DEVICE_RECHECK_NS;
    int (*sleep)(const void *chan, uint64_t deadline_ns) = stepwise.block != NULL ? stepwise.block : sleeper_wait;
    (void)self;
    if (sleep == NULL || sleep(chan, deadline) == KERR_INVAL) {
        pause_with_lock_released(deadline);
    }
}

static void sleep_port_expect(void *self, const void *chan) {
    (void)self;
    if (stepwise.begin != NULL) {
        stepwise.begin(chan);
    }
}

static void sleep_port_unexpect(void *self) {
    (void)self;
    if (stepwise.cancel != NULL) {
        stepwise.cancel();
    }
}

static void sleep_port_wake_all(void *self, const void *chan) {
    (void)self;
    if (sleeper_wake != NULL) {
        (void)sleeper_wake(chan, UINT32_MAX);
    }
}

/* Who is asking: the current thread, from the scheduler (`irqwait_set_identity`);
 * 0 before one is installed, on the boot path, where nothing holds an object
 * lock (only a live repair takes them, and it runs in a thread). */
static uint64_t (*identity)(void);

void irqwait_set_identity(uint64_t (*who)(void)) {
    identity = who;
}

static uint64_t sleep_port_who(void *self) {
    (void)self;
    return identity != NULL ? identity() : 0u;
}

/* A take that has waited seconds: the lock's whole state and who asks, so a
 * sleeping deadlock (which leaves the machine running) names itself. */
static void sleep_port_held(void *self, int32_t delta) {
    (void)self;
    count_hold(delta);
}

static void sleep_port_stuck(void *self, const void *lock) {
    const struct rwlock *l = lock;
    (void)self;
    kprintf("RWLOCK STUCK: %p readers %u writer %d writers_waiting %u owner %llu; asked by %llu\n",
            lock, (unsigned)l->readers, (int)l->writer, (unsigned)l->writers_waiting,
            (unsigned long long)l->owner, (unsigned long long)sleep_port_who(NULL));
}

struct sleep_port irqwait_sleep_port(void) {
    return (struct sleep_port){.wait = sleep_port_wait, .wake_all = sleep_port_wake_all,
                               .expect = sleep_port_expect, .unexpect = sleep_port_unexpect,
                               .who = sleep_port_who, .stuck = sleep_port_stuck, .held = sleep_port_held,
                               .self = NULL};
}
