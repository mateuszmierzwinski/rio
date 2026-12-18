/* ktimer — see ktimer.h (plan C0.4). */
#include "core/ktimer.h"

#include <stddef.h>

void ktimer_queue_init(struct ktimer_queue *q) {
    q->head = NULL;
    q->fired = 0;
}

/* unlink removes t from q if it is there; true when it was. */
static bool unlink(struct ktimer_queue *q, struct ktimer *t) {
    for (struct ktimer **p = &q->head; *p != NULL; p = &(*p)->next) {
        if (*p == t) {
            *p = t->next;
            t->next = NULL;
            return true;
        }
    }
    return false;
}

/* insert puts t after every timer due at or before its deadline (FIFO among
 * equals). */
static void insert(struct ktimer_queue *q, struct ktimer *t) {
    struct ktimer **p = &q->head;
    while (*p != NULL && (*p)->deadline_ns <= t->deadline_ns) {
        p = &(*p)->next;
    }
    t->next = *p;
    *p = t;
}

void ktimer_arm(struct ktimer_queue *q, struct ktimer *t, uint64_t deadline_ns, ktimer_fn fn,
                void *ctx) {
    if (t->armed) {
        (void)unlink(q, t);
    }
    t->deadline_ns = deadline_ns;
    t->fn = fn;
    t->ctx = ctx;
    t->armed = true;
    insert(q, t);
}

bool ktimer_cancel(struct ktimer_queue *q, struct ktimer *t) {
    if (!t->armed) {
        return false;
    }
    t->armed = false;
    return unlink(q, t);
}

/* count_due counts the timers due at now_ns: the most one expiry fires. */
static uint32_t count_due(const struct ktimer_queue *q, uint64_t now_ns) {
    uint32_t n = 0;
    for (const struct ktimer *t = q->head; t != NULL && t->deadline_ns <= now_ns; t = t->next) {
        n++;
    }
    return n;
}

uint32_t ktimer_expire(struct ktimer_queue *q, uint64_t now_ns) {
    uint32_t budget = count_due(q, now_ns);
    uint32_t n = 0;
    while (n < budget && q->head != NULL && q->head->deadline_ns <= now_ns) {
        struct ktimer *t = q->head;
        q->head = t->next;
        t->next = NULL;
        t->armed = false; /* before the call: the callback may arm it, or another, again */
        q->fired++;
        n++;
        t->fn(t, t->ctx);
    }
    return n;
}

uint64_t ktimer_next(const struct ktimer_queue *q) {
    return q->head != NULL ? q->head->deadline_ns : KTIMER_NEVER;
}
