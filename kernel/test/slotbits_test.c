#include "core/slotbits.h"

#include <stdlib.h>

#include "ktest.h"

#define SLOTS 512u

/* A set walked by slotbits_next visits what a walk of the table visits, in the same order. */
static void same_as_a_walk(const uint64_t *bits, const bool *model, uint32_t slots) {
    uint32_t at = slotbits_next(bits, slots, 0);
    for (uint32_t i = 0; i < slots; i++) {
        if (model[i]) {
            KTEST_CHECK((at) == (i));
            at = slotbits_next(bits, slots, at + 1u);
        }
        KTEST_CHECK((slotbits_has(bits, i)) == (model[i]));
    }
    KTEST_CHECK((at) == (slots));
}

static void test_empty_full_and_edges(void) {
    uint64_t bits[SLOTBITS_WORDS(SLOTS)] = {0};
    bool model[SLOTS] = {false};
    same_as_a_walk(bits, model, SLOTS);
    slotbits_put(bits, 0), slotbits_put(bits, 63), slotbits_put(bits, 64), slotbits_put(bits, 511);
    model[0] = model[63] = model[64] = model[511] = true;
    same_as_a_walk(bits, model, SLOTS);
    KTEST_CHECK((slotbits_next(bits, SLOTS, 65)) == (511u));
    KTEST_CHECK((slotbits_next(bits, SLOTS, 512)) == (512u));
    KTEST_CHECK((slotbits_next(bits, SLOTS, 9999)) == (512u));
    slotbits_drop(bits, 511), model[511] = false;
    same_as_a_walk(bits, model, SLOTS);
    slotbits_fill(bits, SLOTS);
    for (uint32_t i = 0; i < SLOTS; i++) {
        model[i] = true;
    }
    same_as_a_walk(bits, model, SLOTS);
}

/* A table that is not a whole number of words: nothing past its end is ever a member. */
static void test_a_short_table(void) {
    uint64_t bits[SLOTBITS_WORDS(100u)];
    slotbits_fill(bits, 100u);
    KTEST_CHECK((slotbits_next(bits, 100u, 99)) == (99u));
    KTEST_CHECK((slotbits_next(bits, 100u, 100)) == (100u));
    KTEST_CHECK((bits[1] >> 36) == (0ull));
}

static void test_a_random_run_against_the_walk(void) {
    uint64_t bits[SLOTBITS_WORDS(SLOTS)] = {0};
    bool model[SLOTS] = {false};
    srand(20261228);
    for (uint32_t step = 0; step < 20000u; step++) {
        uint32_t slot = (uint32_t)rand() % SLOTS;
        if (rand() % 2 == 0) {
            slotbits_put(bits, slot), model[slot] = true;
        } else {
            slotbits_drop(bits, slot), model[slot] = false;
        }
        if (step % 500u == 0u) {
            same_as_a_walk(bits, model, SLOTS);
        }
    }
    same_as_a_walk(bits, model, SLOTS);
}

/* A round from a cursor meets the members as `(cursor + step) % slots` does. */
static void test_a_round_from_a_cursor(void) {
    uint64_t bits[SLOTBITS_WORDS(SLOTS)] = {0};
    bool model[SLOTS] = {false};
    srand(7);
    for (uint32_t trial = 0; trial < 400u; trial++) {
        uint32_t cursor = trial < 4u ? (trial == 0u ? 0u : trial == 1u ? SLOTS - 1u : trial == 2u ? 64u : 63u)
                                     : (uint32_t)rand() % SLOTS;
        struct slotbits_round r = slotbits_round_from(cursor);
        for (uint32_t k = 0; k < 6u; k++) {
            uint32_t slot = (uint32_t)rand() % SLOTS;
            bool put = rand() % 3 != 0 && trial % 50u != 49u; /* now and then the set empties */
            if (put) {
                slotbits_put(bits, slot), model[slot] = true;
            } else {
                slotbits_drop(bits, slot), model[slot] = false;
            }
        }
        for (uint32_t step = 0; step < SLOTS; step++) {
            uint32_t i = (cursor + step) % SLOTS;
            if (model[i]) {
                KTEST_CHECK(slotbits_round_next(bits, SLOTS, &r) == i);
            }
        }
        KTEST_CHECK(slotbits_round_next(bits, SLOTS, &r) == SLOTS);
        KTEST_CHECK(slotbits_round_next(bits, SLOTS, &r) == SLOTS); /* and stays done */
    }
}

int main(void) {
    KTEST_RUN(test_a_round_from_a_cursor);
    KTEST_RUN(test_empty_full_and_edges);
    KTEST_RUN(test_a_short_table);
    KTEST_RUN(test_a_random_run_against_the_walk);
    return ktest_failures();
}
