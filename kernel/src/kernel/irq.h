/* irq — one handler per interrupt source.
 *
 * Thinner than its counterpart on the architecture this migrated from,
 * because the controller does more: `plic.h` owns enabling, claiming and
 * completing, so what is left here is a table and a dispatch. There is no
 * "interrupt chip port" to abstract, because there is one controller
 * standard across the architecture rather than one per vendor.
 *
 * Handlers run **with interrupts masked**, on whatever kernel stack the
 * interrupt landed on, and are expected to be short: a handler that wants to
 * do real work wakes something that can.
 */
#ifndef MINIKERN_KERNEL_IRQ_H
#define MINIKERN_KERNEL_IRQ_H

#include <stdbool.h>
#include <stdint.h>

/* The PLIC's architectural maximum. The JH7110 uses 136 sources and QEMU's
 * virt machine fewer; sizing for the limit costs 16 KiB of .bss and means no
 * board can present a source this table cannot hold. */
#define IRQ_MAX_SOURCES 1024u

struct irq_handler {
    void (*handle)(void *self);
    void *self;
    const char *name; /* "nvme0_irq": what the registry, and KDL, call it */
    /* Runs **without the kernel lock**, as soon as the trap claims it (E2.6):
     * for a deadline that a lock held for tens of milliseconds would miss, as
     * the display's vsync does. Such a handler may touch only its device and
     * state nothing else writes while it can run, must not call anything that
     * takes or assumes the lock, kprintf included, and must not sleep. */
    bool lockless;
};

/* Installs a handler and enables the source at the controller. KERR_INVAL
 * for an out-of-range source, a handler without a name or a source that already has a handler —
 * silently replacing one is how two drivers come to share an interrupt and
 * each believe it is theirs. */
int irq_register(uint32_t source, const struct irq_handler *h);

/* Every source with a handler enabled again at the controller (a restored
 * kernel's, whose controller a reboot reset); lockless ones are routed by
 * their owners. */
void irq_enable_registered(void);

/* Whether the source's handler runs without the kernel lock. */
bool irq_is_lockless(uint32_t source);

/* Runs the handler for a claimed source. Called from the trap path, which
 * completes the interrupt afterwards. An unclaimed source is counted and
 * reported once, because an interrupt nobody handles will otherwise fire for
 * ever and the machine will do nothing else. */
void irq_dispatch(uint32_t source);

/* Asks for `source` to be masked **once its claim is completed** — for a
 * handler of a level-triggered line it cannot lower itself. Masking it in
 * the handler is the bug this exists for: the trap completes the claim
 * after the handler returns, and the PLIC ignores a completion for a
 * source that is not enabled, so the gateway never forwarded that source
 * again (the NVMe interrupt, ROADMAP §8). */
void irq_mask_when_completed(uint32_t source);

/* Called by the trap right after the claim is completed: applies a mask
 * the handler asked for. */
void irq_completed(uint32_t source);

/* Every handler: its source, its name and how often it ran, until fn says
 * stop (false). */
void irq_each(bool (*fn)(uint32_t source, const char *name, uint64_t taken));

/* How many interrupts have been dispatched, and how many had no handler. */
uint64_t irq_count(void);
uint64_t irq_spurious(void);

#endif
