#include <assert.h>
#include <stdio.h>

#include "padset.h"

static void test_a_pad_has_a_place_until_it_goes(void) {
    struct padset s = {0};
    assert(padset_what(&s, 7) == PADSET_UNKNOWN && padset_place(&s, 7) == -1);
    assert(padset_add(&s, 7) == 0 && padset_add(&s, 9) == 1);
    assert(padset_what(&s, 7) == PADSET_PAD && padset_place(&s, 9) == 1);
    assert(padset_remove(&s, 7) == 0);
    assert(padset_what(&s, 7) == PADSET_UNKNOWN && padset_place(&s, 7) == -1);
    assert(padset_add(&s, 3) == 0); /* the freed place is the next pad's */
}

static void test_what_is_no_pad_is_not_asked_again(void) {
    struct padset s = {0};
    padset_refuse(&s, 6);
    assert(padset_what(&s, 6) == PADSET_NOT_A_PAD && padset_place(&s, 6) == -1);
    assert(padset_remove(&s, 6) == -1 && padset_what(&s, 6) == PADSET_UNKNOWN);
    assert(padset_add(&s, 6) == 0);
    padset_refuse(&s, 6); /* a pad is not made no pad by a late refusal */
    assert(padset_what(&s, 6) == PADSET_PAD);
}

static void test_a_fifth_pad_and_numbers_past_the_table(void) {
    struct padset s = {0};
    for (uint32_t d = 0; d < PADSET_PLACES; d++) {
        assert(padset_add(&s, d) == (int)d);
    }
    assert(padset_add(&s, 10) == -1 && padset_what(&s, 10) == PADSET_NOT_A_PAD);
    assert(padset_remove(&s, 2) == 2 && padset_remove(&s, 10) == -1);
    assert(padset_add(&s, 10) == 2);
    assert(padset_what(&s, PADSET_DEVICES) == PADSET_NOT_A_PAD);
    assert(padset_add(&s, PADSET_DEVICES) == -1 && padset_remove(&s, 99) == -1);
    padset_refuse(&s, 99);
}

int main(void) {
    test_a_pad_has_a_place_until_it_goes();
    test_what_is_no_pad_is_not_asked_again();
    test_a_fifth_pad_and_numbers_past_the_table();
    puts("padset: ok");
    return 0;
}
