/* irqthread — an interrupt whose work is done by a thread (plan C0.3).
 *
 * A handler runs with the kernel lock held and cannot wait. What follows an
 * interrupt of a GPU can: it talks to the firmware and waits for it. So the
 * interrupt only asks the device whether it was its own, and a thread named
 * after the source does the rest, as Linux's threaded interrupts do.
 *
 * **The source stays masked until the thread is done.** Its line is level
 * triggered: it stays up until the device is served, and unmasked it would
 * interrupt for ever before the thread ran once. An interrupt that comes
 * meanwhile is not lost: the line is still up when the source is unmasked. */
#ifndef MINIKERN_KERNEL_IRQTHREAD_H
#define MINIKERN_KERNEL_IRQTHREAD_H

#include <stdbool.h>
#include <stdint.h>

/* The driver's, for as long as the kernel runs; the rest is this module's. */
struct irqthread {
    const char *name;           /* "pvr_irq": the source's and the thread's */
    uint32_t source;
    bool (*check)(void *self);  /* in the interrupt: is it ours? Must not wait. NULL: always */
    void (*work)(void *self);   /* in the thread: serves the device, so that its line goes down */
    void *self;

    bool pending;
    uint64_t works;             /* how often `work` ran */
};

/* Starts the thread and registers the source. KERR_INVAL without a name or
 * work, KERR_EXIST for a source that is taken. */
int irqthread_register(struct irqthread *t);

#endif
