/* ktimer — a deadline-ordered queue of one-shot timers (plan C0.4).
 *
 * Intrusive: a struct ktimer lives in its owner (a GPU queue's timeout, a
 * delayed work item), so arming allocates nothing. The queue is kept sorted
 * by deadline, equal deadlines in the order they were armed. `ktimer_expire`
 * runs, in order, every timer whose deadline has come, each exactly once;
 * a callback may arm its own timer again. One expiry fires at most as many
 * timers as were due when it began, each popped from the live queue, so a
 * callback may arm or cancel any timer (itself included) safely, and one
 * re-armed for a deadline already past cannot keep an expiry looping. Whoever owns
 * the queue arms the hardware timer for `ktimer_next` (the kernel's beat).
 *
 * Callbacks run where `ktimer_expire` is called: in timer context they must
 * not sleep. Work that sleeps goes through core/kwork.h's delayed work.
 * Not locked: callers hold the kernel lock. Pure, host-tested (ktimer_test).
 */
#ifndef MINIKERN_CORE_KTIMER_H
#define MINIKERN_CORE_KTIMER_H

#include <stdbool.h>
#include <stdint.h>

#define KTIMER_NEVER UINT64_MAX

struct ktimer;
typedef void (*ktimer_fn)(struct ktimer *t, void *ctx);

struct ktimer {
    struct ktimer *next;
    uint64_t deadline_ns;
    ktimer_fn fn;
    void *ctx;
    bool armed;
};

struct ktimer_queue {
    struct ktimer *head;
    uint64_t fired;
};

void ktimer_queue_init(struct ktimer_queue *q);

/* Arms t for deadline_ns (re-arming moves it). fn must not be NULL. */
void ktimer_arm(struct ktimer_queue *q, struct ktimer *t, uint64_t deadline_ns, ktimer_fn fn,
                void *ctx);

/* Disarms t; true when it was armed (and so will not fire). */
bool ktimer_cancel(struct ktimer_queue *q, struct ktimer *t);

/* Fires every timer due at now_ns, in deadline order; returns how many. */
uint32_t ktimer_expire(struct ktimer_queue *q, uint64_t now_ns);

/* The earliest deadline, or KTIMER_NEVER when nothing is armed. */
uint64_t ktimer_next(const struct ktimer_queue *q);

#endif
