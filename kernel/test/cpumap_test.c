/* CPU numbers and harts (core/cpumap.h). */
#include "core/cpumap.h"

#include "ktest.h"

#define JH7110 0x1eull /* place 0 is the S7 monitor, 1 to 4 the U74s */
#define VIRT 0xfull    /* QEMU: every hart runs programs */

static void the_board_has_a_hole_at_zero(void) {
    KTEST_CHECK(cpumap_harts_of(1u << 0, JH7110) == 1u << 1);
    KTEST_CHECK(cpumap_harts_of(1u << 3, JH7110) == 1u << 4);
    KTEST_CHECK(cpumap_harts_of(0xf, JH7110) == JH7110);
    KTEST_CHECK(cpumap_cpus_of(JH7110, JH7110) == 0xf);
    KTEST_CHECK(cpumap_cpus_of(1u << 4, JH7110) == 1u << 3);
}

static void no_hole_changes_nothing(void) {
    KTEST_CHECK(cpumap_harts_of(0x5, VIRT) == 0x5 && cpumap_cpus_of(0xa, VIRT) == 0xa);
}

static void what_is_not_there_is_nobody(void) {
    KTEST_CHECK(cpumap_harts_of(1u << 4, JH7110) == 0 && cpumap_harts_of(~0ull, JH7110) == JH7110);
    KTEST_CHECK(cpumap_cpus_of(1u << 0, JH7110) == 0);
    KTEST_CHECK(cpumap_harts_of(~0ull, 0) == 0 && cpumap_cpus_of(~0ull, 0) == 0);
    KTEST_CHECK(cpumap_harts_of(1ull << 63, ~0ull) == 1ull << 63);
}

static void there_and_back(void) {
    for (uint64_t cpus = 0; cpus < 16u; cpus++) {
        KTEST_CHECK(cpumap_cpus_of(cpumap_harts_of(cpus, JH7110), JH7110) == cpus);
    }
}

int main(void) {
    KTEST_RUN(the_board_has_a_hole_at_zero);
    KTEST_RUN(no_hole_changes_nothing);
    KTEST_RUN(what_is_not_there_is_nobody);
    KTEST_RUN(there_and_back);
    return ktest_failures();
}
