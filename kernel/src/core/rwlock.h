/* rwlock — a sleeping reader/writer lock, for holders that wait on a device.
 *
 * `irqwait_device` admits one holder. A filesystem wants more: any number of
 * operations that only read, or one that writes, so a long read (a live
 * check, a 20 MiB file streamed) does not stop every other reader. Like
 * `irqwait_device` it is held **across a device wait**, which lets the kernel
 * lock go — that is what makes a second thread able to arrive at all.
 *
 * **Every call is made with the kernel lock held**, which is what makes each
 * test-and-set below one step; a waiter releases it through the sleep port.
 *
 * **A waiting writer closes the door.** A reader that arrives while a writer
 * waits waits too, so a stream of reads (or one long check followed by more)
 * cannot hold a writer off for ever: once the readers inside leave, the writer
 * goes next. Readers are not starved in turn, because a writer holds the lock
 * for one operation and every waiter is woken when it leaves.
 *
 * Not re-entrant: a holder that takes it again (in either mode) while a writer
 * waits waits for itself. Callers take it at their public entry points only.
 *
 * Pure: host-tested (`test/rwlock_test.c`) with threads and a mutex standing
 * in for the kernel lock. */
#ifndef MINIKERN_CORE_RWLOCK_H
#define MINIKERN_CORE_RWLOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "core/ports.h"

/* `readers`, `writer` and `writers_waiting` are protected by the kernel lock
 * (the callers'), never by the lock itself. */
struct rwlock {
    volatile uint32_t readers;         /* holding it shared */
    volatile bool writer;              /* holding it exclusive */
    volatile uint32_t writers_waiting; /* asked for it exclusive, not yet in */
    uint64_t shared_waits;             /* takes that had to wait: contention, counted */
    uint64_t exclusive_waits;
    uint64_t owner; /* the exclusive holder's `who`, while `writer` */
    uint32_t sleepers; /* takes inside their wait now: a give wakes only when there is one */
    struct sleep_port sleep;
};

/* Rounds of waiting (each a bounded sleep, 2 ms in the kernel) before a take
 * reports itself through the sleep port's `stuck`: 2500 ≈ 5 s. */
#define RWLOCK_STUCK_WAITS 2500u

/* An unheld lock whose waiters sleep through `sleep`. */
void rwlock_init(struct rwlock *l, struct sleep_port sleep);

/* Shared: waits while a writer holds it **or waits for it**. */
void rwlock_take_shared(struct rwlock *l);
void rwlock_give_shared(struct rwlock *l);

/* Exclusive: announces itself (closing the door to new readers), then waits
 * until nobody holds it in either mode. */
void rwlock_take_exclusive(struct rwlock *l);
void rwlock_give_exclusive(struct rwlock *l);

/* Whether the caller holds `l` exclusive (the sleep port's `who` says who is
 * asking): so an operation that holds an object can read it through code
 * that takes the object shared, rather than wait for itself. */
bool rwlock_mine(const struct rwlock *l);

#endif /* MINIKERN_CORE_RWLOCK_H */
