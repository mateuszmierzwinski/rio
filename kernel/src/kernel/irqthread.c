/* irqthread — see irqthread.h. */
#include "kernel/irqthread.h"

#include <stddef.h>

#include "arch/riscv/plic.h"
#include "core/errno.h"
#include "kernel/irq.h"
#include "kernel/sched.h"

/* Linux's default for interrupt threads: before any ordinary work, and with
 * room above for a program that asked to be. */
#define IRQTHREAD_PRIORITY 50u

static void interrupted(void *self) {
    struct irqthread *t = self;
    if (t->check != NULL && !t->check(t->self)) {
        return;
    }
    t->pending = true;
    irq_mask_when_completed(t->source);
    (void)sched_wake_on(t, 1);
}

static void serve(void *self) {
    struct irqthread *t = self;
    for (;;) {
        while (!t->pending) {
            (void)sched_wait_on(t, 0);
        }
        t->pending = false;
        t->work(t->self);
        t->works++;
        plic_enable(t->source);
    }
}

/* The source first: it is what can be refused, and a thread without one
 * would wait for ever. An interrupt before the thread runs waits in
 * `pending`. */
int irqthread_register(struct irqthread *t) {
    const struct irq_handler h = {.handle = interrupted, .self = t, .name = t->name};
    int rc;
    if (t->name == NULL || t->work == NULL) {
        return KERR_INVAL;
    }
    rc = irq_register(t->source, &h);
    return rc != KERR_OK ? rc : sched_start_kernel_thread(t->name, serve, t, IRQTHREAD_PRIORITY);
}
