/* cpumap — see cpumap.h. */
#include "core/cpumap.h"

uint64_t cpumap_harts_of(uint64_t cpus, uint64_t present) {
    uint64_t harts = 0;
    for (; present != 0; present &= present - 1u, cpus >>= 1) {
        harts |= (cpus & 1u) != 0 ? present & -present : 0u; /* the lowest place left */
    }
    return harts;
}

uint64_t cpumap_cpus_of(uint64_t harts, uint64_t present) {
    uint64_t cpus = 0, bit = 1;
    for (; present != 0; present &= present - 1u, bit <<= 1) {
        cpus |= (harts & present & -present) != 0 ? bit : 0u;
    }
    return cpus;
}
