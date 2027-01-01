/* trng_jh7110 — the JH7110's true random number generator (plan K11.2;
 * Matt, 2026-12-31: "Do random-number generator (hardware if supported by
 * board)").
 *
 * A block at rng@1600c000 that gathers noise, conditions it and hands out
 * 256 bits at a time. Its registers are taken from OpenBSD's driver for the
 * same block (stfrng.c, ISC licence: read for its facts, nothing copied)
 * and its place, clocks and reset from the device tree's own node
 * ("starfive,jh7110-trng"). Driving it is: clear what it has pending, ask
 * for 256-bit outputs, seed it; then, whenever it says a number is ready,
 * take the eight words and ask for the next (or seed it anew when it says
 * its generator has locked up).
 *
 * The step is written over the registers as plain memory, so a host test
 * plays the block. What is taken is only ever mixed into the kernel's pool
 * (kernel/entropy.h) with everything else: nothing rests on this block alone. */
#ifndef MINIKERN_DRIVERS_TRNG_JH7110_H
#define MINIKERN_DRIVERS_TRNG_JH7110_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"

#define TRNG_WORDS 8u /* one number: 256 bits */

/* The block's registers, as word indices. */
#define TRNG_CTRL 0u
#define TRNG_STAT 1u
#define TRNG_MODE 3u
#define TRNG_ISTAT 5u
#define TRNG_DATA 8u /* eight words from here */

#define TRNG_CTRL_RANDOMIZE 1u
#define TRNG_CTRL_RESEED 2u
#define TRNG_STAT_SEEDED (1u << 9)
#define TRNG_MODE_256 (1u << 3)
#define TRNG_ISTAT_READY (1u << 0)
#define TRNG_ISTAT_LOCKUP (1u << 4)

struct trng_jh7110 {
    volatile uint32_t *regs; /* NULL: no block */
    uint64_t numbers;        /* 256-bit numbers taken */
    uint64_t reseeds;        /* times it was seeded anew after a lock-up */
    uint64_t not_ready;      /* looks that found nothing to take */
};

/* The block begun: pending states cleared, 256-bit outputs chosen, a seed asked for. */
void trng_jh7110_begin(struct trng_jh7110 *t, volatile uint32_t *regs);

/* One look at the block: when it is seeded and a number is ready, the
 * number into `out` (TRNG_WORDS words), the next one asked for, and true.
 * False, with `out` untouched, when there is nothing to take yet. */
bool trng_jh7110_take(struct trng_jh7110 *t, uint32_t out[TRNG_WORDS]);

/* The block found in the device tree, clocked, released and begun.
 * KERR_NOENT when the tree has no such node. */
int trng_jh7110_init(struct trng_jh7110 *t, const struct fdt *fdt);

#endif
