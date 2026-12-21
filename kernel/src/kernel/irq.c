#include "kernel/irq.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/plic.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/kobject.h"

static struct irq_handler handlers[IRQ_MAX_SOURCES];
static struct kobject names[IRQ_MAX_SOURCES];
static bool complained[IRQ_MAX_SOURCES];
static uint64_t dispatched;
static uint64_t taken[IRQ_MAX_SOURCES];
static uint64_t spurious;

int irq_register(uint32_t source, const struct irq_handler *h) {
    if (source == 0 || source >= IRQ_MAX_SOURCES || h->handle == NULL ||
        h->name == NULL) {
        return KERR_INVAL;
    }
    if (handlers[source].handle != NULL) {
        return KERR_EXIST;
    }
    handlers[source] = *h;
    (void)kobject_register(&names[source], KOBJ_IRQ, 0, h->name);
    plic_enable(source);
    return KERR_OK;
}

void irq_enable_registered(void) {
    for (uint32_t i = 1; i < IRQ_MAX_SOURCES; i++) {
        if (handlers[i].handle != NULL && !handlers[i].lockless) {
            plic_enable(i);
        }
    }
}

bool irq_is_lockless(uint32_t source) {
    return source < IRQ_MAX_SOURCES && handlers[source].handle != NULL && handlers[source].lockless;
}

void irq_dispatch(uint32_t source) {
    if (source >= IRQ_MAX_SOURCES || handlers[source].handle == NULL) {
        spurious++;
        /* Said once per source. An interrupt with no handler re-asserts
         * immediately, so a message per occurrence is a machine that does
         * nothing but print — and the source is disabled for the same
         * reason: left enabled, it would starve everything else. */
        if (source < IRQ_MAX_SOURCES && !complained[source]) {
            complained[source] = true;
            kprintf("irq: source %u has no handler; disabling it\n", source);
            plic_disable(source);
        }
        return;
    }
    __atomic_add_fetch(&dispatched, 1u, __ATOMIC_RELAXED); /* lockless handlers count too */
    taken[source]++;
    handlers[source].handle(handlers[source].self);
}

static bool mask_after_completion[IRQ_MAX_SOURCES];

void irq_mask_when_completed(uint32_t source) {
    if (source < IRQ_MAX_SOURCES) {
        mask_after_completion[source] = true;
    }
}

void irq_completed(uint32_t source) {
    if (source < IRQ_MAX_SOURCES && mask_after_completion[source]) {
        mask_after_completion[source] = false;
        plic_disable(source);
    }
}

void irq_each(bool (*fn)(uint32_t source, const char *name, uint64_t count)) {
    for (uint32_t i = 0; i < IRQ_MAX_SOURCES; i++) {
        if (handlers[i].handle != NULL && !fn(i, handlers[i].name, taken[i])) {
            return;
        }
    }
}

uint64_t irq_count(void) {
    return dispatched;
}

uint64_t irq_spurious(void) {
    return spurious;
}
