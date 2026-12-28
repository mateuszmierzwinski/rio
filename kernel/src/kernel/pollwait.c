/* pollwait — see pollwait.h. */
#include "kernel/pollwait.h"

#include <stddef.h>

#include "kernel/sched.h"

#define WAITERS 256u
#define FILTER_WORDS 4u

struct pollwaiter {
    uint64_t filter[FILTER_WORDS];
    uint64_t tid;   /* whose it is; 0: free */
    bool asleep;
    bool begun; /* its look has begun and it has not slept since: a change marks it */
    bool everything; /* the filter cannot be trusted: any change wakes */
};

static struct pollwaiter waiters[WAITERS];
static uint32_t top; /* one past the highest record ever used: where walks stop */
static struct pollwaiter *looking; /* whose look is being collected */
static bool everyone;
static uint64_t woken, unfiltered, changes;

/* A file's bit: its address, less the bits every allocation shares, spread
 * by a multiplication. */
static uint32_t bit_of(const struct file *f) {
    return (uint32_t)((((uint64_t)(uintptr_t)f >> 4) * 0x9e3779b97f4a7c15ull) >> 56);
}

/* A record whose thread is gone (killed in its sleep: it never came back to
 * give the record up) is free again. */
static bool is_free(const struct pollwaiter *w) {
    uint64_t ns;
    return w->tid == 0 || !sched_thread_cpu_ns(w->tid, &ns);
}

/* A record nobody has; with `ask`, one whose thread is gone too. */
static struct pollwaiter *free_record(bool ask) {
    for (uint32_t i = 0; i < WAITERS; i++) {
        if (waiters[i].tid == 0 || (ask && is_free(&waiters[i]))) {
            top = i + 1u > top ? i + 1u : top;
            return &waiters[i];
        }
    }
    return NULL;
}

struct pollwaiter *pollwait_begin(void) {
    /* Only a full table pays for asking the scheduler which threads live. */
    struct pollwaiter *w = free_record(false);
    w = w != NULL ? w : free_record(true);
    if (w != NULL) {
        *w = (struct pollwaiter){.tid = sched_current_tid()};
    }
    return w;
}

void pollwait_look(struct pollwaiter *w) {
    for (uint32_t i = 0; i < FILTER_WORDS; i++) {
        w->filter[i] = 0;
    }
    w->everything = false;
    if (looking != NULL && looking != w) {
        looking->everything = true; /* its look is not over: what it meets from now is lost */
    }
    looking = w;
    w->begun = true;
    sched_wait_begin(w); /* a change from here on is not slept through (plan K4.2, 2b) */
}

bool pollwait_looked(struct pollwaiter *w) {
    if (looking == w) {
        looking = NULL;
    } else {
        w->everything = true; /* another look began inside this one */
    }
    return !w->everything;
}

void pollwait_met(const struct file *f) {
    if (looking != NULL && f != NULL && looking->tid == sched_current_tid()) {
        uint32_t bit = bit_of(f);
        looking->filter[bit / 64u] |= 1ull << (bit % 64u);
    }
}

void pollwait_sleep(struct pollwaiter *w, uint64_t deadline_ns) {
    w->asleep = true;
    w->begun = false;
    (void)sched_wait_block(w, deadline_ns); /* at once when a change came since the look began */
    w->asleep = false;
}

void pollwait_end(struct pollwaiter *w) {
    if (looking == w) {
        looking = NULL;
    }
    if (w->begun) {
        sched_wait_cancel();
    }
    w->tid = 0;
}

void pollwait_changed(const struct file *f) {
    uint32_t bit = f != NULL ? bit_of(f) : 0u;
    changes++;
    for (uint32_t i = 0; i < top; i++) {
        struct pollwaiter *w = &waiters[i];
        bool all = everyone || f == NULL || w->everything;
        if (w->tid == 0 || (!w->asleep && !w->begun) || (!all && (w->filter[bit / 64u] >> (bit % 64u) & 1u) == 0)) {
            continue;
        }
        woken += w->asleep ? 1u : 0u;
        unfiltered += all && w->asleep ? 1u : 0u;
        (void)sched_wake_on(w, 1u); /* a waiter still looking is marked: its sleep will not happen */
    }
}

void pollwait_wake_everyone(bool on) {
    everyone = on;
}

void pollwait_counts(uint64_t *out_woken, uint64_t *out_unfiltered, uint64_t *out_changes) {
    *out_woken = woken;
    *out_unfiltered = unfiltered;
    *out_changes = changes;
}
