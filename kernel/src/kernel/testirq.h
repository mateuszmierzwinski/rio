/* testirq — an interrupt that exists to be tested (plan C0.3), part of
 * /dev/rio-test: served by a thread (kernel/irqthread.h) that sleeps before it
 * lowers the line, as a GPU driver's will.
 *
 * In QEMU it is real: the goldfish clock's alarm, a level-triggered line into
 * the PLIC. The board has no spare device to raise one, so there the dispatch
 * is called directly, and only the thread's half is tested. */
#ifndef MINIKERN_KERNEL_TESTIRQ_H
#define MINIKERN_KERNEL_TESTIRQ_H

#include <stdint.h>

#include "core/fdt.h"

/* What the test program reads. With the source masked until the thread is
 * done, each interrupt is one check and one work. */
struct testirq_counts {
    uint32_t checks;
    uint32_t works;
    uint32_t in_interrupt; /* work that ran with no thread to sleep in: a bug */
    uint32_t real;         /* 1 with a device behind it */
};

int testirq_install(const struct fdt *fdt);
void testirq_raise(void);
struct testirq_counts testirq_counts(void);

#endif
