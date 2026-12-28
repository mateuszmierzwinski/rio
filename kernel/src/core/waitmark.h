#ifndef MINIKERN_CORE_WAITMARK_H
#define MINIKERN_CORE_WAITMARK_H

#include <stdbool.h>

/* **A sleep that cannot lose a wake, without one lock round the sleeper's look and its sleep**
 * (plan K4.2, stage 2b; docs/kernel/locking.md).
 *
 * A sleeper waits for a condition somebody else makes true and then wakes it. With one lock held
 * from the look at the condition to the sleep, no wake can fall between the two. Without it the
 * sleep is three steps, and each of the mark's calls is made under the scheduler's lock:
 *
 *   waitmark_begin(w, chan)       "I am about to look at what `chan` stands for"
 *   ... the look, under whatever protects the condition, or nothing ...
 *   waitmark_must_block(w)        false: a wake came since the begin, do not sleep
 *
 * and a waker, after it has made the condition true, calls `waitmark_wake` for every thread: it
 * answers whether the thread is asleep on the channel and must be made runnable, and marks a
 * thread that has begun and not yet slept, which that thread's `waitmark_must_block` then sees.
 * Whatever the order of the two sides' steps, a sleeper is never left asleep with the condition
 * true and its wake already made (`waitmark_test` tries every order).
 *
 * What it does not give: a wake counts for whoever has begun on the channel, so a sleeper may be
 * told to look again for nothing. Every caller loops on its condition already. */
struct waitmark {
    const void *chan; /* what the thread waits for; NULL: nothing */
    bool expecting;   /* begun, not yet asleep */
    bool woken;       /* a wake came for it since the begin, or ended its sleep */
};

void waitmark_begin(struct waitmark *w, const void *chan);

/* At the sleep: true when the thread is to sleep (its channel stays, for the waker to find it
 * asleep), false when a wake came first (the mark is cleared, `woken` left true for the caller). */
bool waitmark_must_block(struct waitmark *w);

/* A begin that is not followed by a sleep after all (the look found the condition true). */
void waitmark_cancel(struct waitmark *w);

/* A wake on `chan` as it meets one thread, `asleep` saying whether the thread sleeps. True: the
 * caller makes the thread runnable (its mark says `woken` and waits for nothing any more). */
bool waitmark_wake(struct waitmark *w, const void *chan, bool asleep);

#endif
