/* ports.h — every interface the core consumes, in one place.
 *
 * The core is the hexagon's centre: it knows these ports and nothing else.
 * Board and arch code (src/board, src/arch) implement them, and the
 * composition root (src/board/<board>/main.c) wires concrete adapters in.
 * The core never includes a board or arch header. */
#ifndef MINIKERN_CORE_PORTS_H
#define MINIKERN_CORE_PORTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A character device the console can write to (a UART, later a framebuffer
 * or a network log). write delivers len bytes as-is: newline translation is
 * the device's business, because a serial terminal and a file differ. */
struct console_port {
    void (*write)(void *self, const char *buf, size_t len);
    /* The bytes exactly as given — no CR before each LF. NULL when the
     * device cannot (the SBI firmware adds the CR itself). */
    void (*write_untranslated)(void *self, const char *buf, size_t len);
    /* **Queued**: the bytes are taken and sent later, by the device's own
     * interrupt, so the caller does not wait for the wire. `translate` adds
     * the CR before each LF. NULL, or a device without its interrupt, sends
     * them now instead. `write` stays synchronous and sends whatever is
     * queued first, so a kernel line is never stuck behind a buffer. */
    void (*queue)(void *self, const char *buf, size_t len, bool translate);
    void *self;
};

/* Bytes typed at a console. read blocks until at least one byte is there
 * (or returns a negative errno, e.g. when interrupted) and returns how
 * many it copied, at most n. */
struct console_input_port {
    int32_t (*read)(void *self, void *buf, uint32_t n);
    int (*ready)(void *self);  /* a read would not block */
    void *self;
};

/* What the machine can do when the kernel has nothing left to run. */
struct power_port {
    void (*idle)(void *self);      /* wait for an interrupt; may return */
    void (*poweroff)(void *self);  /* returns only if the firmware refused */
    void *self;
};

/* Whole pages of kernel memory, mapped and addressable by the kernel. alloc
 * returns KERR_OK with *virt set to npages contiguous, page-aligned bytes,
 * or KERR_NOMEM; free hands back exactly what one alloc returned. */
struct page_port {
    int (*alloc)(void *self, uint32_t npages, void **virt);
    void (*free)(void *self, void *virt, uint32_t npages);
    void *self;
};

/* A network device: sends one complete Ethernet frame (no FCS). Returns
 * KERR_OK, or KERR_AGAIN when its transmit ring is full. */
struct netdev_port {
    int (*send)(void *self, const uint8_t *frame, uint32_t len);
    void *self;
};

/* Where a network device delivers each received frame (without FCS). The
 * frame is valid only during the call. */
struct frame_sink {
    void (*frame)(void *self, const uint8_t *frame, uint32_t len);
    void *self;
};

/* An interrupt controller. ack returns the pending interrupt's ID (claiming
 * it), or an ID >= IRQ_MAX_LINES when nothing is pending; eoi completes it. */
struct irq_chip_port {
    uint32_t (*ack)(void *self);
    void (*eoi)(void *self, uint32_t id);
    void (*enable)(void *self, uint32_t id);
    void *self;
};

/* A temperature sensor: milli-degrees Celsius, or a negative errno. One
 * reading, no filtering — a policy that wants an average keeps its own. */
struct thermal_port {
    int (*read_mC)(void *self, int32_t *mC);
    void *self;
};

/* The CPU clock and the regulator that feeds it, as one port: they are
 * changed together and in an order only the board knows (raise the voltage
 * before the frequency, lower it after), and splitting them would let a
 * caller get that order wrong. */
struct cpuclock_port {
    int (*set)(void *self, uint32_t khz, uint32_t mv);
    void *self;
};

/* The monotonic clock, in nanoseconds since boot: what a deadline is
 * measured against (core/waitq.h, core/ktimer.h). The kernel's reads the
 * timebase; a host test's is a variable it moves by hand. */
struct clock_port {
    uint64_t (*now_ns)(void *self);
    void *self;
};

/* **One holder at a time, across a wait that lets the kernel lock go.**
 *
 * A device that waits for its interrupt releases the kernel lock for the
 * length of the transfer, so a second thread can enter whatever called it —
 * a driver's command path, a buffer cache's slot table — in the middle of
 * the first one's operation. `take` blocks (sleeping when the caller is a
 * thread) until nobody holds it; `give` lets the next one in. Not
 * re-entrant: a holder that takes it again waits for itself for ever, so a
 * user takes it only at its public entry points.
 *
 * The kernel's is `irqwait_device_port`; a host test passes a fake or a
 * mutex; `take == NULL` means no exclusion is needed (boot, one thread). */
struct exclusion_port {
    void (*take)(void *self);
    void (*give)(void *self);
    void *self;
    /* Optional: whether nobody holds it **and nobody else can come to hold it until the caller waits**
     * (the kernel's callers hold the kernel lock, so between this answer and the caller's next wait the
     * object is the caller's alone). A user with something short that never waits may then do it without
     * `take` and `give`. NULL: no such promise (a host test's mutex), and every use takes it. */
    bool (*idle)(void *self);
};

/* **A wait for somebody else to leave, which lets the kernel lock go.**
 *
 * What a sleeping lock built in the core (`core/rwlock.h`) needs from the
 * kernel: its callers hold the kernel lock, and a waiter must release it or
 * the holder it waits for can never run. `wait` is **one bounded wait** — it
 * returns when `wake_all` names `chan`, or after a short deadline, or at
 * once — and the caller always looks again, so a wake that found no sleeper
 * costs a recheck, never a hang. The kernel's is `irqwait_sleep_port`; a host
 * test's is a condition variable over a mutex standing in for the kernel
 * lock. */
struct sleep_port {
    void (*wait)(void *self, const void *chan);
    void (*wake_all)(void *self, const void *chan);
    /* **A wait in three steps** (plan K4.2, stage 2b; core/waitmark.h): `expect` before the caller's
     * last look at what it waits for, then `wait`, which returns at once when a `wake_all` on the
     * channel came since; `unexpect` when the look found there is nothing to wait for. Both NULL: the
     * look and the wait are atomic by whatever lock the port's owner holds across them. */
    void (*expect)(void *self, const void *chan);
    void (*unexpect)(void *self);
    /* Who is asking — the current thread — for a lock that lets its own
     * exclusive holder through (`rwlock_mine`). NULL: no identity, and no
     * holder is ever recognised. */
    uint64_t (*who)(void *self);
    /* Told once when one take has waited RWLOCK_STUCK_WAITS rounds (seconds):
     * an instrument, so a sleeping deadlock names its lock. NULL: silent. */
    void (*stuck)(void *self, const void *lock);
    /* Told +1 when the caller starts holding state in a lock (it took it, or
     * queued as a waiting writer) and -1 when it lets go. The kernel counts
     * it per thread, so a thread its process's exit ends is never ended
     * while it holds one — its release would never run (`sched_hold`).
     * NULL: not counted. */
    void (*held)(void *self, int32_t delta);
    void *self;
};

static inline void exclusion_take(const struct exclusion_port *p) {
    if (p->take != NULL) {
        p->take(p->self);
    }
}

static inline void exclusion_give(const struct exclusion_port *p) {
    if (p->give != NULL) {
        p->give(p->self);
    }
}

#endif