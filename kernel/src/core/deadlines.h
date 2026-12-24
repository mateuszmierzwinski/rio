/* deadlines — which sleeper's time comes first, without asking every one.
 *
 * The scheduler has to know the soonest deadline any sleeping thread has
 * (to arm a timer for it) and, at a tick, which have passed. It found both
 * by walking the sleepers: a microsecond each time, on every return to a
 * program, 60,000 times a second under Firefox's hundred timers.
 *
 * A heap answers without the walk: the sleepers ordered by deadline, each
 * in it once (it knows where each one is, so a new deadline moves the
 * entry). A timer wheel was built beside it and both were measured on one
 * kernel (plan K8.2, `refs/minikern/2026-12-24-deadlines.txt`): a lookup
 * cost 1.18 us by the walk, 0.14 us from the wheel, 0.07 us from the heap,
 * and the heap stayed.
 *
 * A sleeper is a slot number below DEADLINES_SLOTS. **An entry may be
 * stale**: a thread woken early, or ended, is not taken out, because the
 * wake paths are many and one that forgot would leave a sleeper never
 * woken — the opposite mistake to the one that is safe. So every answer is
 * checked with the caller's `still`, which says whether the slot still
 * sleeps until exactly that time, and what fails it is dropped then.
 * Setting a slot's deadline again replaces its entry.
 *
 * No memory but the structure, no clock but the caller's; used under the
 * kernel lock.
 */
#ifndef MINIKERN_CORE_DEADLINES_H
#define MINIKERN_CORE_DEADLINES_H

#include <stdbool.h>
#include <stdint.h>

#define DEADLINES_SLOTS 512u
#define DEADLINES_NONE 0xffffu

/* Whether `slot` still sleeps until `at`. */
typedef bool (*deadline_still)(void *ctx, uint32_t slot, uint64_t at);

struct deadline_heap {
    uint64_t at[DEADLINES_SLOTS];   /* by heap position */
    uint16_t slot[DEADLINES_SLOTS]; /* by heap position */
    uint16_t where[DEADLINES_SLOTS]; /* by slot: its position + 1, 0 when it is not in */
    uint32_t n;
};

void deadline_heap_set(struct deadline_heap *h, uint32_t slot, uint64_t at);
/* The soonest deadline still slept until, 0 for none. */
uint64_t deadline_heap_soonest(struct deadline_heap *h, deadline_still still, void *ctx);
/* A slot whose deadline is at or before `now`, taken out; DEADLINES_NONE
 * when there is none left. */
uint32_t deadline_heap_take_due(struct deadline_heap *h, uint64_t now, deadline_still still, void *ctx);

#endif
