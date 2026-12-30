/* dice: the same seed gives the same throws, and a throw stays below its sides. */
#include "dice.h"

#include "check.h"

static void test_one_seed_one_run(void) {
    struct dice a = dice_seeded(42), b = dice_seeded(42), c = dice_seeded(43);
    uint32_t same = 0, other = 0;
    for (uint32_t i = 0; i < 100; i++) {
        uint32_t thrown = dice_throw(&a, 1000);
        same += thrown == dice_throw(&b, 1000) ? 1u : 0u;
        other += thrown == dice_throw(&c, 1000) ? 1u : 0u;
        CHECK(thrown < 1000);
    }
    CHECK(same == 100 && other < 100);
}

static void test_no_sides_and_no_seed(void) {
    struct dice zero = dice_seeded(0);
    uint32_t seen = 0;
    CHECK(dice_throw(&zero, 0) == 0);
    for (uint32_t i = 0; i < 64; i++) {
        seen |= 1u << dice_throw(&zero, 6);
    }
    CHECK(seen == 0x3fu); /* a seed of 0 still throws every side */
}

int main(void) {
    RUN(test_one_seed_one_run);
    RUN(test_no_sides_and_no_seed);
    return check_failures != 0;
}
