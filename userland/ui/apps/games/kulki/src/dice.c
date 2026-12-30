#include "dice.h"

void dice_seed(struct dice *d, uint64_t seed) {
    d->state = seed;
}

/* SplitMix64 (Steele, Lea and Flood): one add and three mixes a number, and
 * every seed, 0 included, gives a full sequence. */
uint32_t dice_next(struct dice *d) {
    uint64_t z = (d->state += 0x9e3779b97f4a7c15u);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return (uint32_t)((z ^ (z >> 31)) >> 32);
}

/* Numbers above the last whole multiple of `below` are thrown again, so no
 * result is likelier than another. */
uint32_t dice_below(struct dice *d, uint32_t below) {
    uint32_t limit, thrown;
    if (below == 0) {
        return 0;
    }
    limit = UINT32_MAX - UINT32_MAX % below;
    do {
        thrown = dice_next(d);
    } while (thrown >= limit);
    return thrown % below;
}

int32_t dice_between(struct dice *d, int32_t low, int32_t high) {
    return high > low ? low + (int32_t)dice_below(d, (uint32_t)(high - low) + 1u) : low;
}
