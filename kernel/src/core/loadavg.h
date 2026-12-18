/* loadavg — the 1, 5 and 15 minute load averages, as pure arithmetic.
 *
 * Linux's definition, so `uptime` and `top` mean here what they mean there:
 * every five seconds the number of runnable threads is sampled, and each
 * average moves towards it by an exponential decay whose time constant is
 * its period. Fixed point with 11 fraction bits, and the same three decay
 * factors (EXP_1, EXP_5, EXP_15), so a constant load of n converges to n.
 *
 * Pure: no clock, no scheduler. The kernel samples (`kernel/procfiles.c`);
 * this decides what a sample does, and is tested on the host.
 */
#ifndef MINIKERN_CORE_LOADAVG_H
#define MINIKERN_CORE_LOADAVG_H

#include <stdint.h>

#define LOADAVG_SHIFT 11u
#define LOADAVG_ONE (1u << LOADAVG_SHIFT)
/* How often a sample is due: Linux's LOAD_FREQ. */
#define LOADAVG_PERIOD_NS 5000000000ull

struct loadavg {
    uint64_t avg[3]; /* 1, 5 and 15 minutes, fixed point */
};

/* Folds one sample of `runnable` threads into every average. */
void loadavg_sample(struct loadavg *l, uint32_t runnable);

/* One average as hundredths, rounded as Linux's /proc/loadavg rounds:
 * 1.5 is 150. `which` is 0, 1 or 2; anything else is 0. */
uint32_t loadavg_hundredths(const struct loadavg *l, uint32_t which);

#endif
