/* kwork — work run later, in thread context, and delayed work (plan C0.4).
 *
 * **Work** is an intrusive item: a function to run in a worker thread,
 * where it may sleep (a GPU driver's IRQ handler queues the part that waits
 * on the firmware). `kwork_queue` adds it once: an item already queued is
 * not queued twice, as Linux's queue_work. The worker calls
 * `kwork_run_pending`, which runs what was queued when it began; an item
 * that queues itself again runs at the next call, never in a loop.
 *
 * **Delayed work** is a work item and a timer (core/ktimer.h): at the
 * deadline the timer queues the work. Scheduling again moves the deadline;
 * cancelling disarms the timer and takes the work off the queue.
 *
 * The queue wakes its worker through a sleep port (core/ports.h; NULL in a
 * test that runs the queue itself). Not locked: callers hold the kernel
 * lock. Pure, host-tested (kwork_test).
 */
#ifndef MINIKERN_CORE_KWORK_H
#define MINIKERN_CORE_KWORK_H

#include <stdbool.h>
#include <stdint.h>

#include "core/ktimer.h"
#include "core/ports.h"

struct kwork;
typedef void (*kwork_fn)(struct kwork *w);

struct kwork {
    struct kwork *next;
    kwork_fn fn;
    bool queued;
};

struct kwork_queue {
    struct kwork *head;
    struct kwork *tail;
    const struct sleep_port *wake;
    uint64_t ran;
};

struct kdelayed_work {
    struct kwork work;
    struct ktimer timer;
    struct kwork_queue *wq;
};

void kwork_queue_init(struct kwork_queue *q, const struct sleep_port *wake);
void kwork_init(struct kwork *w, kwork_fn fn);

/* Queues w; false when it is already queued (it runs once either way). */
bool kwork_queue(struct kwork_queue *q, struct kwork *w);

/* Takes w off the queue; true when it was queued (and so will not run). */
bool kwork_cancel(struct kwork_queue *q, struct kwork *w);

/* Runs the work queued when the call began; returns how many ran. */
uint32_t kwork_run_pending(struct kwork_queue *q);

void kdelayed_init(struct kdelayed_work *d, struct kwork_queue *wq, kwork_fn fn);

/* Queues d's work at deadline_ns on timers' expiry (re-scheduling moves it). */
void kdelayed_schedule(struct kdelayed_work *d, struct ktimer_queue *timers, uint64_t deadline_ns);

/* Disarms the timer and dequeues the work; true when either was pending. */
bool kdelayed_cancel(struct kdelayed_work *d, struct ktimer_queue *timers);

#endif
