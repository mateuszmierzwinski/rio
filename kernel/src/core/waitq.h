/* waitq — wait for a condition, with a deadline, without losing a wake (C0.4).
 *
 * `waitq_wait` checks the condition, and only if it is false (and the
 * deadline has not passed) sleeps once through the sleep port, then checks
 * again. The port's wait is bounded and returns on any wake of the channel
 * (core/ports.h), so a wake that came between the check and the sleep costs
 * one recheck, never a missed event: the property a driver waiting on its
 * firmware needs. The condition is checked once more at the deadline, so an
 * event that landed exactly then is not reported as a timeout.
 *
 * `waitq_wake` wakes everyone waiting on the queue; each rechecks its own
 * condition. Not locked: callers hold the kernel lock, which the sleep port
 * releases while asleep. Pure, host-tested (waitq_test).
 */
#ifndef MINIKERN_CORE_WAITQ_H
#define MINIKERN_CORE_WAITQ_H

#include <stdbool.h>
#include <stdint.h>

#include "core/ports.h"

struct waitq {
    struct sleep_port sleep;
    struct clock_port clock;
    uint64_t sleeps;   /* times a waiter slept */
    uint64_t timeouts; /* waits that ended at their deadline */
};

void waitq_init(struct waitq *wq, struct sleep_port sleep, struct clock_port clock);

/* KERR_OK once cond(ctx) holds, or KERR_TIMEDOUT when the deadline (in the
 * clock port's nanoseconds) passes with it still false. */
int waitq_wait(struct waitq *wq, bool (*cond)(void *ctx), void *ctx, uint64_t deadline_ns);

void waitq_wake(struct waitq *wq);

#endif
