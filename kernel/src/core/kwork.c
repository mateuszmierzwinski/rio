/* kwork — see kwork.h (plan C0.4). */
#include "core/kwork.h"

#include <stddef.h>

void kwork_queue_init(struct kwork_queue *q, const struct sleep_port *wake) {
    *q = (struct kwork_queue){NULL, NULL, wake, 0};
}

void kwork_init(struct kwork *w, kwork_fn fn) {
    *w = (struct kwork){NULL, fn, false};
}

bool kwork_queue(struct kwork_queue *q, struct kwork *w) {
    if (w->queued) {
        return false;
    }
    w->queued = true;
    w->next = NULL;
    if (q->tail != NULL) {
        q->tail->next = w;
    } else {
        q->head = w;
    }
    q->tail = w;
    if (q->wake != NULL && q->wake->wake_all != NULL) {
        q->wake->wake_all(q->wake->self, q);
    }
    return true;
}

bool kwork_cancel(struct kwork_queue *q, struct kwork *w) {
    struct kwork *prev = NULL;
    for (struct kwork *p = q->head; p != NULL; prev = p, p = p->next) {
        if (p != w) {
            continue;
        }
        if (prev != NULL) {
            prev->next = p->next;
        } else {
            q->head = p->next;
        }
        if (q->tail == p) {
            q->tail = prev;
        }
        p->next = NULL;
        p->queued = false;
        return true;
    }
    return false;
}

/* pop takes the head of the queue off it. */
static struct kwork *pop(struct kwork_queue *q) {
    struct kwork *w = q->head;
    q->head = w->next;
    if (q->head == NULL) {
        q->tail = NULL;
    }
    w->next = NULL;
    w->queued = false; /* before the call: it may queue itself again */
    return w;
}

uint32_t kwork_run_pending(struct kwork_queue *q) {
    uint32_t budget = 0;
    for (const struct kwork *w = q->head; w != NULL; w = w->next) {
        budget++;
    }
    uint32_t n = 0;
    while (n < budget && q->head != NULL) {
        struct kwork *w = pop(q);
        q->ran++;
        n++;
        w->fn(w);
    }
    return n;
}

void kdelayed_init(struct kdelayed_work *d, struct kwork_queue *wq, kwork_fn fn) {
    kwork_init(&d->work, fn);
    d->timer = (struct ktimer){0};
    d->wq = wq;
}

/* delayed_fire is the timer's callback: the deadline came, queue the work. */
static void delayed_fire(struct ktimer *t, void *ctx) {
    struct kdelayed_work *d = ctx;
    (void)t;
    (void)kwork_queue(d->wq, &d->work);
}

void kdelayed_schedule(struct kdelayed_work *d, struct ktimer_queue *timers, uint64_t deadline_ns) {
    ktimer_arm(timers, &d->timer, deadline_ns, delayed_fire, d);
}

bool kdelayed_cancel(struct kdelayed_work *d, struct ktimer_queue *timers) {
    bool timer = ktimer_cancel(timers, &d->timer);
    bool work = kwork_cancel(d->wq, &d->work);
    return timer || work;
}
