/* fair — the arithmetic of proportional-share scheduling.
 *
 * Pure functions: no clock, no threads, no locks, nothing from `arch/` or
 * `board/`. The scheduler keeps the state and decides *when*; this file
 * decides *how much*, which makes the part that is easy to get subtly wrong
 * the part that can be tested on the host.
 *
 * The model is weighted virtual time. Each thread has a **weight** from its
 * nice value, and accumulates **virtual runtime** at a rate inversely
 * proportional to that weight: a heavy thread's clock runs slow, so it is
 * chosen more often. Picking the smallest virtual runtime therefore shares
 * the processor in proportion to weight, without any thread being starved —
 * a thread that is passed over keeps its virtual time while others advance,
 * so it becomes the smallest eventually and unconditionally.
 *
 * The nice-to-weight table is Linux's, as an **interface fact** rather than
 * borrowed code: a program that asks for nice -5 expects a particular share
 * of the processor, in the same way that it expects `ENOENT` to be 2. Each
 * step is about 1.25x, which is what makes one nice level worth roughly ten
 * percent of the processor between two threads.
 */
#ifndef MINIKERN_CORE_FAIR_H
#define MINIKERN_CORE_FAIR_H

#include <stdbool.h>
#include <stdint.h>

#define FAIR_NICE_MIN (-20)
#define FAIR_NICE_MAX 19
#define FAIR_NICE0_WEIGHT 1024u

/* `nice` brought into range. Out-of-range values are clamped rather than
 * refused, which is what POSIX requires of `setpriority`. */
int32_t fair_clamp_nice(int32_t nice);

/* The weight a nice value is worth. Clamps, so it is safe on any input. */
uint32_t fair_weight_of_nice(int32_t nice);

/* How much virtual time `ran_ns` of real time is worth to a thread of this
 * weight: `ran_ns * NICE0_WEIGHT / weight`. A nice-0 thread's virtual clock
 * runs at real speed, a heavier thread's slower, a lighter thread's faster.
 *
 * Computed so that a long run cannot overflow: the multiplication is split
 * across the division rather than done first. */
uint64_t fair_vruntime_delta(uint64_t ran_ns, uint32_t weight);

/* The slice a thread of `weight` deserves when the runnable threads weigh
 * `total_weight` between them, given a target latency and a floor.
 *
 * `target_ns` is the period in which every runnable thread should get a
 * turn; a thread's share of it is its share of the weight. The floor exists
 * because a slice shorter than the cost of switching to it spends the
 * processor on switching: with many runnable threads the period stretches
 * instead of the slices shrinking without limit.
 */
uint64_t fair_slice_ns(uint32_t weight, uint32_t total_weight, uint64_t target_ns,
                       uint64_t min_ns);

/* Where a thread's virtual clock should be set when it becomes runnable
 * after not being so — a new thread, or one that has been asleep.
 *
 * It must not keep the virtual time it had: a thread that slept for a second
 * would be a second of virtual time behind everything else and would then
 * monopolise the processor until it caught up. Nor may it simply take the
 * minimum, which would hand a thread that sleeps repeatedly a fresh claim
 * every time. It takes the minimum **less a bounded credit**, so waking is
 * worth a little — enough that an interactive thread is served promptly —
 * and no more.
 */
uint64_t fair_wake_vruntime(uint64_t own, uint64_t minimum, uint64_t credit_ns);

/* **The floor of the virtual clocks only moves forward** (2026-12-26).
 *
 * A thread's virtual clock is the processor time it has had, by weight, and
 * the floor is what a woken or new thread is placed by. It was the least
 * clock among the threads runnable at that moment, which goes *back* when
 * the only thing running is young: a shell with half a second on its clock
 * starts six programs near half a second, and a daemon that has run for ten
 * seconds since the boot (the sound server) is ten seconds "ahead" of them
 * all: it gets no turn until each newcomer has used ten seconds itself. A
 * film's sound stopped, and its picture with it, whenever anything else was
 * busy. Kept as the greatest such minimum ever seen, the floor follows
 * whoever runs alone, sleepers are lifted to it when they wake, and nobody
 * is left with a lifetime's clock against a newcomer's.
 *
 * `least` is the least clock among runnable threads now, `any` whether there
 * is one. */
uint64_t fair_floor_next(uint64_t floor, uint64_t least, bool any);

/* Where a **new** thread's virtual clock starts: at its creator's, or at
 * a slice past the minimum when the creator is behind that (or there is
 * none: 0).
 *
 * Not the waker's credit (2026-12-26). A new thread was placed like one
 * that woke, the credit ahead of everybody, and a program that starts
 * programs in a loop is then an endless supply of threads at the head of
 * the queue: each lives and dies inside its credit, and a thread that
 * really did wake (a terminal, at a key) waits behind them all, 14 ms on
 * average and 65 ms at worst behind four such loops. A child continues its
 * creator's account, and is at least `debit_ns` (a slice) behind the head
 * of the queue: placed at the head, the newborns of such a loop still run
 * before every thread that has been running steadily, which then gets no
 * turn at all (a screen sharer timed out). */
uint64_t fair_start_vruntime(uint64_t creator, uint64_t minimum, uint64_t debit_ns);

#endif
