/* The boot's progress (core/bootprogress.h): marks, programs, the glide. */
#include <stdint.h>

#include "core/bootprogress.h"
#include "ktest.h"

static void test_marks_only_go_forward(void) {
    struct bootprogress p = {0, 0};
    bootprogress_reach(&p, BOOTPROGRESS_NETWORK_UP);
    bootprogress_reach(&p, BOOTPROGRESS_SCREEN_ON); /* behind: nothing */
    KTEST_CHECK(p.target == BOOTPROGRESS_NETWORK_UP);
    bootprogress_reach(&p, UINT32_MAX);
    KTEST_CHECK(p.target == BOOTPROGRESS_DONE);
}

/* Programs bring it ever closer to PROGRAMS_END, each less than the last,
 * and never past it, however many start. */
static void test_programs_approach_their_end(void) {
    struct bootprogress p = {BOOTPROGRESS_NETWORK_UP, 0};
    uint32_t before = p.target, step_before = UINT32_MAX;
    for (uint32_t i = 0; i < 12u; i++) {
        bootprogress_program_started(&p);
        KTEST_CHECK(p.target > before && p.target - before <= step_before);
        step_before = p.target - before, before = p.target;
    }
    KTEST_CHECK(p.target > 800u && p.target < BOOTPROGRESS_PROGRAMS_END);
    for (uint32_t i = 0; i < 100000u; i++) {
        bootprogress_program_started(&p);
    }
    KTEST_CHECK(p.target == BOOTPROGRESS_PROGRAMS_END);
    bootprogress_reach(&p, BOOTPROGRESS_DONE);
    bootprogress_program_started(&p); /* done stays done */
    KTEST_CHECK(p.target == BOOTPROGRESS_DONE);
}

/* The bar glides: every step forward, never past the target, there in the end. */
static void test_the_bar_follows(void) {
    struct bootprogress p = {600, 0};
    uint32_t last = 0, steps = 0;
    while (bootprogress_step(&p) < 600u && steps < 100u) {
        KTEST_CHECK(p.shown > last && p.shown <= 600u);
        last = p.shown, steps++;
    }
    KTEST_CHECK(p.shown == 600u && steps > 5u && steps < 40u);
    KTEST_CHECK(bootprogress_step(&p) == 600u); /* at rest */
    p.shown = 900u;                             /* a wrong record */
    KTEST_CHECK(bootprogress_step(&p) == 600u);
}

int main(void) {
    KTEST_RUN(test_marks_only_go_forward);
    KTEST_RUN(test_programs_approach_their_end);
    KTEST_RUN(test_the_bar_follows);
    return ktest_failures();
}
