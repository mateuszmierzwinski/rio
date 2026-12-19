/* testirq — see testirq.h. */
#include "kernel/testirq.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/irq.h"
#include "kernel/irqthread.h"
#include "kernel/sched.h"

/* The goldfish clock's registers, as QEMU's documentation of `virt` gives
 * them. */
#define CLOCK_TIME_LOW 0x00u /* reading it holds TIME_HIGH still */
#define CLOCK_TIME_HIGH 0x04u
#define CLOCK_ALARM_LOW 0x08u /* writing it sets the alarm */
#define CLOCK_ALARM_HIGH 0x0cu
#define CLOCK_IRQ_ENABLED 0x10u
#define CLOCK_CLEAR_INTERRUPT 0x1cu

#define NO_DEVICE_SOURCE (IRQ_MAX_SOURCES - 1u) /* no board wires it */
#define WORK_SLEEPS_NS 3000000ull

static volatile uint8_t *clock_regs;
static struct testirq_counts counts;

static volatile uint32_t *reg(uint32_t offset) {
    return (volatile uint32_t *)(uintptr_t)(clock_regs + offset);
}

static bool check(void *self) {
    (void)self;
    counts.checks++;
    return true;
}

static void work(void *self) {
    (void)self;
    if (!sched_sleep_until(timer_ns() + WORK_SLEEPS_NS)) {
        counts.in_interrupt++;
    }
    if (clock_regs != NULL) {
        *reg(CLOCK_CLEAR_INTERRUPT) = 1;
    }
    counts.works++;
}

static struct irqthread thread = {
    .name = "testirq", .source = NO_DEVICE_SOURCE, .check = check, .work = work};

static void find_the_clock(const struct fdt *fdt) {
    char path[64];
    phys_t base = 0;
    uint64_t size = 0, source = 0;
    struct fdt_prop p;
    if (fdt_find_compatible(fdt, "google,goldfish-rtc", path, sizeof path) != KERR_OK ||
        fdt_device_reg(fdt, path, 0, &base, &size) != KERR_OK ||
        fdt_get_prop(fdt, path, "interrupts", &p) != KERR_OK ||
        fdt_prop_cells(&p, 0, 1, &source) != KERR_OK) {
        return;
    }
    clock_regs = mmu_map_device(base, size);
    if (clock_regs != NULL) {
        thread.source = (uint32_t)source;
        counts.real = 1;
        *reg(CLOCK_IRQ_ENABLED) = 1;
    }
}

int testirq_install(const struct fdt *fdt) {
    find_the_clock(fdt);
    return irqthread_register(&thread);
}

void testirq_raise(void) {
    if (clock_regs != NULL) {
        uint32_t low = *reg(CLOCK_TIME_LOW); /* an alarm for now: it goes at once */
        *reg(CLOCK_ALARM_HIGH) = *reg(CLOCK_TIME_HIGH);
        *reg(CLOCK_ALARM_LOW) = low;
        return;
    }
    irq_dispatch(thread.source);
    irq_completed(thread.source);
}

struct testirq_counts testirq_counts(void) {
    return counts;
}
