/* slotbits — which slots of a table are of a kind, as one bit each (plan K4.2, stage 0).
 *
 * The scheduler asked "which threads are runnable?" and "which are blocked?" by walking all 512
 * slots of its table, at every pick of a thread and every wake, with the kernel lock held. A set
 * kept as bits is walked by its members only, in the same ascending order a walk of the table
 * visits them, so a loop over it does exactly what the walk did. Pure; host-tested against the
 * walk (slotbits_test). The caller keeps a set in step with what it describes. */
#ifndef MINIKERN_CORE_SLOTBITS_H
#define MINIKERN_CORE_SLOTBITS_H

#include <stdbool.h>
#include <stdint.h>

#define SLOTBITS_WORD 64u

/* A set over `slots` slots is `SLOTBITS_WORDS(slots)` words, zeroed for the empty set. */
#define SLOTBITS_WORDS(slots) (((slots) + SLOTBITS_WORD - 1u) / SLOTBITS_WORD)

static inline void slotbits_put(uint64_t *bits, uint32_t slot) {
    bits[slot / SLOTBITS_WORD] |= 1ull << (slot % SLOTBITS_WORD);
}

static inline void slotbits_drop(uint64_t *bits, uint32_t slot) {
    bits[slot / SLOTBITS_WORD] &= ~(1ull << (slot % SLOTBITS_WORD));
}

static inline bool slotbits_has(const uint64_t *bits, uint32_t slot) {
    return (bits[slot / SLOTBITS_WORD] >> (slot % SLOTBITS_WORD)) & 1u;
}

/* Every slot below `slots` put: the set a walk of the whole table is. */
void slotbits_fill(uint64_t *bits, uint32_t slots);

/* The first member at or after `from`, or `slots` when there is none. */
uint32_t slotbits_next(const uint64_t *bits, uint32_t slots, uint32_t from);

/* **A round of the table from a cursor**: the members in the order `(cursor + step) % slots` meets
 * them, from the cursor to the table's end and then from its start up to the cursor. */
struct slotbits_round {
    uint32_t cursor, at;
    bool wrapped;
};

static inline struct slotbits_round slotbits_round_from(uint32_t cursor) {
    return (struct slotbits_round){cursor, cursor, false};
}

/* The round's next member, or `slots` when it is done. */
uint32_t slotbits_round_next(const uint64_t *bits, uint32_t slots, struct slotbits_round *r);

#endif
