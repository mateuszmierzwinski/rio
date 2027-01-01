/* The random-number block's step, against the block played in memory. */
#include <string.h>

#include "drivers/trng_jh7110.h"
#include "ktest.h"

static uint32_t regs[16];
static struct trng_jh7110 trng;

static void test_beginning_clears_chooses_and_seeds(void) {
    memset(regs, 0, sizeof regs);
    trng_jh7110_begin(&trng, regs);
    KTEST_CHECK(regs[TRNG_ISTAT] == 0xffffffffu && regs[TRNG_MODE] == TRNG_MODE_256 && regs[TRNG_CTRL] == TRNG_CTRL_RESEED);
}

static void test_nothing_is_taken_before_it_is_seeded_or_ready(void) {
    uint32_t out[TRNG_WORDS] = {7, 7, 7, 7, 7, 7, 7, 7};
    memset(regs, 0, sizeof regs);
    trng_jh7110_begin(&trng, regs);
    regs[TRNG_CTRL] = 0;
    KTEST_CHECK(!trng_jh7110_take(&trng, out) && out[0] == 7u && regs[TRNG_CTRL] == 0u); /* not seeded: left alone */
    regs[TRNG_STAT] = TRNG_STAT_SEEDED;
    regs[TRNG_ISTAT] = 0;
    KTEST_CHECK(!trng_jh7110_take(&trng, out) && out[0] == 7u);
    KTEST_CHECK(regs[TRNG_CTRL] == TRNG_CTRL_RANDOMIZE && trng.not_ready == 2u && trng.numbers == 0u); /* seeded: a number asked for */
}

static void test_a_ready_number_is_taken_and_the_next_asked_for(void) {
    uint32_t out[TRNG_WORDS] = {0};
    memset(regs, 0, sizeof regs);
    trng_jh7110_begin(&trng, regs);
    regs[TRNG_STAT] = TRNG_STAT_SEEDED;
    regs[TRNG_ISTAT] = TRNG_ISTAT_READY;
    for (uint32_t i = 0; i < TRNG_WORDS; i++) {
        regs[TRNG_DATA + i] = 0x1000u + i;
    }
    KTEST_CHECK(trng_jh7110_take(&trng, out) && out[0] == 0x1000u && out[7] == 0x1007u && trng.numbers == 1u);
    KTEST_CHECK(regs[TRNG_ISTAT] == TRNG_ISTAT_READY && regs[TRNG_CTRL] == TRNG_CTRL_RANDOMIZE); /* acknowledged, and on to the next */
}

static void test_a_locked_generator_is_seeded_anew(void) {
    uint32_t out[TRNG_WORDS] = {0};
    memset(regs, 0, sizeof regs);
    trng_jh7110_begin(&trng, regs);
    regs[TRNG_STAT] = TRNG_STAT_SEEDED;
    regs[TRNG_ISTAT] = TRNG_ISTAT_LOCKUP;
    KTEST_CHECK(!trng_jh7110_take(&trng, out) && regs[TRNG_CTRL] == TRNG_CTRL_RESEED && trng.reseeds == 1u);
}

static void test_no_block_is_no_numbers(void) {
    uint32_t out[TRNG_WORDS] = {0};
    trng_jh7110_begin(&trng, NULL);
    KTEST_CHECK(!trng_jh7110_take(&trng, out) && trng.not_ready == 0u);
}

int main(void) {
    KTEST_RUN(test_beginning_clears_chooses_and_seeds);
    KTEST_RUN(test_nothing_is_taken_before_it_is_seeded_or_ready);
    KTEST_RUN(test_a_ready_number_is_taken_and_the_next_asked_for);
    KTEST_RUN(test_a_locked_generator_is_seeded_anew);
    KTEST_RUN(test_no_block_is_no_numbers);
    return ktest_failures();
}
