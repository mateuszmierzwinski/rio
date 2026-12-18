#include "core/loadavg.h"

/* 1 / exp(5 s / 1, 5 and 15 minutes), in LOADAVG_SHIFT fixed point: Linux's
 * EXP_1, EXP_5 and EXP_15. */
static const uint64_t decay[3] = {1884u, 2014u, 2037u};

void loadavg_sample(struct loadavg *l, uint32_t runnable) {
    uint64_t active = (uint64_t)runnable * LOADAVG_ONE;
    for (uint32_t i = 0; i < 3u; i++) {
        uint64_t next = l->avg[i] * decay[i] + active * (LOADAVG_ONE - decay[i]);
        /* Rounded up while rising, as Linux's calc_load does, so a constant
         * load reaches its value instead of stopping one step short. */
        if (active >= l->avg[i]) {
            next += LOADAVG_ONE - 1u;
        }
        l->avg[i] = next / LOADAVG_ONE;
    }
}

uint32_t loadavg_hundredths(const struct loadavg *l, uint32_t which) {
    if (which >= 3u) {
        return 0u;
    }
    /* + 1/200 so that the hundredths round to nearest (Linux's FIXED_1/200). */
    return (uint32_t)(((l->avg[which] + LOADAVG_ONE / 200u) * 100u) >> LOADAVG_SHIFT);
}
