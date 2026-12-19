/* unwind — the calls that led to a place, by the frame pointers (plan K3.7).
 *
 * Every kernel function keeps the RISC-V frame record: `s0` is the stack
 * pointer it was entered with, the return address is below it and the
 * caller's `s0` below that. **The stack may be what is broken**, so nothing
 * on it is believed: each record lies above the one before, within
 * UNWIND_STACK of the first, and is read through the caller's `read`, which
 * refuses what is not mapped. Pure. */
#ifndef MINIKERN_CORE_UNWIND_H
#define MINIKERN_CORE_UNWIND_H

#include <stdbool.h>
#include <stdint.h>

#define UNWIND_MOST 48u       /* calls followed */
#define UNWIND_STACK 65536u   /* no kernel stack is larger */

/* Where a walk starts or goes on: `pc` 0 is "not known, begin with the
 * frame's return address"; `fp` 0 ends it. */
struct unwind_at {
    uint64_t pc;
    uint64_t fp;
};

struct unwind_ports {
    void *self;
    bool (*read)(void *self, uint64_t address, uint64_t *value);
    /* A frame whose return address is in the trap vector: what the trap
     * interrupted, from the trap frame at `frame`. False when that was a
     * user program or cannot be read, which ends the walk. */
    bool (*trap)(void *self, uint64_t frame, struct unwind_at *interrupted);
    bool (*is_trap_return)(void *self, uint64_t pc);
    /* One call. `exact`: the pc is an instruction that was about to run, not
     * the one after a call. */
    void (*visit)(void *self, uint64_t pc, bool exact);
};

/* Visits the calls, innermost first; returns how many. `low` is an address
 * on that stack below the first record (its stack pointer). */
uint32_t unwind_walk(struct unwind_at at, uint64_t low, const struct unwind_ports *p);

#endif
