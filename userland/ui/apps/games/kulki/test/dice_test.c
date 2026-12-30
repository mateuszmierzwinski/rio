/* dice: a seed gives its sequence again, numbers stay in their range, nothing asked gives nothing. */
#include "dice.h"

#include <stdbool.h>

#include "check.h"

static void test_a_seed_gives_its_sequence_again(void) {
    struct dice a, b, other;
    uint32_t differing = 0;
    dice_seed(&a, 7), dice_seed(&b, 7), dice_seed(&other, 8);
    for (int i = 0; i < 1000; i++) {
        uint32_t thrown = dice_next(&a);
        CHECK(thrown == dice_next(&b));
        differing += thrown != dice_next(&other) ? 1u : 0u;
    }
    CHECK(differing > 990);
}

static void test_the_seed_nought_is_a_seed(void) {
    struct dice d;
    uint32_t first;
    dice_seed(&d, 0);
    first = dice_next(&d);
    CHECK(first != 0 && first != dice_next(&d));
}

static void test_numbers_stay_below(void) {
    struct dice d;
    uint32_t seen[7] = {0};
    dice_seed(&d, 2026);
    for (int i = 0; i < 7000; i++) {
        uint32_t n = dice_below(&d, 7);
        CHECK(n < 7);
        seen[n < 7 ? n : 0]++;
    }
    for (int i = 0; i < 7; i++) {
        CHECK(seen[i] > 800 && seen[i] < 1200); /* each about a seventh */
    }
    CHECK(dice_below(&d, 1) == 0);
    CHECK(dice_below(&d, UINT32_MAX) < UINT32_MAX);
}

static void test_nothing_asked_gives_nothing(void) {
    struct dice d, untouched;
    dice_seed(&d, 5), dice_seed(&untouched, 5);
    CHECK(dice_below(&d, 0) == 0);
    CHECK(d.state == untouched.state); /* and no number was used up */
}

static void test_between_keeps_both_ends(void) {
    struct dice d;
    bool low = false, high = false;
    dice_seed(&d, 11);
    for (int i = 0; i < 2000; i++) {
        int32_t n = dice_between(&d, -3, 4);
        CHECK(n >= -3 && n <= 4);
        low = low || n == -3, high = high || n == 4;
    }
    CHECK(low && high);
    CHECK(dice_between(&d, 9, 9) == 9);
    CHECK(dice_between(&d, 9, 2) == 9); /* an empty range is its low end */
}

int main(void) {
    test_a_seed_gives_its_sequence_again();
    test_the_seed_nought_is_a_seed();
    test_numbers_stay_below();
    test_nothing_asked_gives_nothing();
    test_between_keeps_both_ends();
    return failures;
}
