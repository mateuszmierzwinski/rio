#include "drivers/trng_jh7110.h"

#include <stddef.h>

void trng_jh7110_begin(struct trng_jh7110 *t, volatile uint32_t *regs) {
    t->regs = regs;
    t->numbers = t->reseeds = t->not_ready = 0;
    if (regs == NULL) {
        return;
    }
    regs[TRNG_ISTAT] = 0xffffffffu; /* written 1 clears: nothing of before is pending */
    regs[TRNG_MODE] = TRNG_MODE_256;
    regs[TRNG_CTRL] = TRNG_CTRL_RESEED;
}

bool trng_jh7110_take(struct trng_jh7110 *t, uint32_t out[TRNG_WORDS]) {
    uint32_t pending;
    bool ready;
    if (t->regs == NULL || (t->regs[TRNG_STAT] & TRNG_STAT_SEEDED) == 0u) {
        t->not_ready += t->regs != NULL ? 1u : 0u;
        return false;
    }
    pending = t->regs[TRNG_ISTAT];
    ready = (pending & TRNG_ISTAT_READY) != 0u;
    if (ready) {
        t->regs[TRNG_ISTAT] = TRNG_ISTAT_READY;
        for (uint32_t i = 0; i < TRNG_WORDS; i++) {
            out[i] = t->regs[TRNG_DATA + i];
        }
        t->numbers++;
    } else {
        t->not_ready++;
    }
    if ((pending & TRNG_ISTAT_LOCKUP) != 0u) {
        t->regs[TRNG_ISTAT] = TRNG_ISTAT_LOCKUP;
        t->regs[TRNG_CTRL] = TRNG_CTRL_RESEED;
        t->reseeds++;
    } else {
        t->regs[TRNG_CTRL] = TRNG_CTRL_RANDOMIZE;
    }
    return ready;
}
