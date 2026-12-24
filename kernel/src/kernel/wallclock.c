#include "kernel/wallclock.h"

#include "arch/riscv/timer.h"

/* The epoch, and the monotonic reading it was taken at.
 *
 * **Both, because one is useless without the other.** Storing only the
 * epoch would make every later call return the same second; storing only
 * the offset would lose it across a re-set. The pair is what lets the
 * monotonic counter carry a wall clock. */
static uint64_t epoch_seconds;
static uint64_t epoch_at_ns;
static bool have_epoch;

/* **Read without the kernel lock** (`clock_gettime` takes none), written
 * with it. The three words above are one fact, so a writer makes this odd
 * while it changes them and even again after, and a reader that saw it odd
 * or changed reads again: no lock, and never half of a new time. */
static uint64_t changes;

/* A second copy of the epoch, in memory programs read (the vDSO's page):
 * changed the same way, odd while it changes. NULL: nobody reads one. */
static struct wallclock_view *view;

static void begin_change(void) {
    __atomic_add_fetch(&changes, 1u, __ATOMIC_SEQ_CST);
    if (view != NULL) {
        __atomic_add_fetch(&view->changes, 1u, __ATOMIC_SEQ_CST);
    }
}

static void end_change(void) {
    if (view != NULL) {
        view->have_epoch = have_epoch ? 1u : 0u;
        view->epoch_seconds = epoch_seconds;
        view->epoch_at_ns = epoch_at_ns;
        __atomic_add_fetch(&view->changes, 1u, __ATOMIC_SEQ_CST);
    }
    __atomic_add_fetch(&changes, 1u, __ATOMIC_SEQ_CST);
}

void wallclock_show_in(struct wallclock_view *where) {
    view = where;
    begin_change(); /* nothing changes but the copy, which is made as any change is */
    end_change();
}

void wallclock_set_epoch(uint64_t unix_seconds) {
    /* **A plausibility floor, because a wrong date is worse than none.**
     * Anything before 2020 is either a parse that fell back to zero or an
     * operator typo, and accepting it would date files to the 1970s while
     * claiming to be real — the one outcome worse than admitting there is no
     * clock. 1577836800 is 2020-01-01. */
    if (unix_seconds < 1577836800ull) {
        return;
    }
    begin_change();
    epoch_seconds = unix_seconds;
    epoch_at_ns = timer_ns();
    have_epoch = true;
    end_change();
}

bool wallclock_is_real(void) {
    return have_epoch;
}

uint64_t wallclock_ns(void) {
    for (;;) {
        uint64_t before = __atomic_load_n(&changes, __ATOMIC_SEQ_CST), now = timer_ns();
        uint64_t ns = have_epoch ? epoch_seconds * 1000000000ull + (now - epoch_at_ns) : now;
        if ((before & 1u) == 0 && __atomic_load_n(&changes, __ATOMIC_SEQ_CST) == before) {
            return ns;
        }
    }
}

uint64_t wallclock_seconds(void) {
    uint64_t now = timer_ns();
    if (!have_epoch) {
        return now / 1000000000ull;
    }
    return epoch_seconds + (now - epoch_at_ns) / 1000000000ull;
}

int wallclock_set_ns(uint64_t unix_ns) {
    uint64_t seconds = unix_ns / 1000000000ull;
    if (seconds < 1577836800ull) {
        return -22; /* EINVAL: the same plausibility floor as the command line's */
    }
    /* The epoch is kept as whole seconds at a counter value, so the counter
     * value is moved back by the fraction: the clock then reads unix_ns now. */
    begin_change();
    epoch_seconds = seconds;
    epoch_at_ns = timer_ns() - unix_ns % 1000000000ull;
    have_epoch = true;
    end_change();
    return 0;
}
