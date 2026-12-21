/* /dev/pcm0's checks from an attacker's side (plan E3.1). The class is a
 * sound device's: ALSA's PCM bugs are shapes and offsets taken on trust
 * (a ring sized by an overflowing product, an mmap reaching past the buffer
 * into what the driver keeps there) and rates that divide by zero. Each case
 * asserts a refusal. The race class (CVE-2022-1048: a buffer freed by a second
 * hw_params while mapped) is the area holds' to stop, and is tried on the
 * board by tests/audio/pcmhostile. */
#include "core/pcmcheck.h"

#include "ktest.h"

#define CLOCK_HZ 12288000ull /* the PWM-DAC's core */
#define COUNTS 256u
#define DIVIDER_MAX 512u

static void test_the_shapes_a_server_asks_for(void) {
    KTEST_CHECK(pcmcheck_shape_fits(480u, 4u));
    KTEST_CHECK(pcmcheck_shape_fits(64u, 2u));
    KTEST_CHECK(pcmcheck_shape_fits(8192u, 16u));
    KTEST_CHECK(pcmcheck_ring_bytes(480u, 4u) == 7680u);
    KTEST_CHECK(pcmcheck_ring_bytes(8192u, 16u) == 524288u);
}

/* Zero, one too few, one too many, and the values that overflow a 32-bit
 * product (0x40000000 frames x 4 periods x 4 bytes wraps to 0). */
static void test_hostile_shapes_are_refused(void) {
    static const uint32_t bad[][2] = {
        {0u, 4u}, {480u, 0u}, {63u, 4u}, {8193u, 4u}, {480u, 1u}, {480u, 17u},
        {0x40000000u, 4u}, {0xffffffffu, 0xffffffffu}, {4u, 0x40000000u},
    };
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(!pcmcheck_shape_fits(bad[i][0], bad[i][1]));
        KTEST_CHECK(pcmcheck_ring_bytes(bad[i][0], bad[i][1]) == 0u);
    }
}

static void test_the_rates_the_jack_gives(void) {
    uint32_t d = 0;
    KTEST_CHECK(pcmcheck_divider_for(CLOCK_HZ, COUNTS, 48000u, DIVIDER_MAX, &d) && d == 1u);
    KTEST_CHECK(pcmcheck_divider_for(CLOCK_HZ, COUNTS, 16000u, DIVIDER_MAX, &d) && d == 3u);
    KTEST_CHECK(pcmcheck_divider_for(CLOCK_HZ, COUNTS, 8000u, DIVIDER_MAX, &d) && d == 6u);
    KTEST_CHECK(pcmcheck_divider_for(12287999ull, COUNTS, 48000u, DIVIDER_MAX, &d) && d == 1u);
}

/* A rate of 0 (a division by zero downstream), ones no divider reaches
 * (44.1 kHz from this clock), one past the fastest, one past the largest
 * divider, and a product that overflows 32 bits. */
static void test_hostile_rates_are_refused(void) {
    static const uint32_t bad[] = {0u, 44100u, 22050u, 96000u, 47000u, 1u, 93u, 0xffffffffu};
    uint32_t d = 77u;
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(!pcmcheck_divider_for(CLOCK_HZ, COUNTS, bad[i], DIVIDER_MAX, &d));
    }
    KTEST_CHECK(!pcmcheck_divider_for(CLOCK_HZ, 0u, 48000u, DIVIDER_MAX, &d));
    KTEST_CHECK(!pcmcheck_divider_for(CLOCK_HZ, COUNTS, 48000u, 0u, &d));
    KTEST_CHECK(!pcmcheck_divider_for(0u, COUNTS, 48000u, DIVIDER_MAX, &d));
    KTEST_CHECK(d == 77u); /* left alone on every refusal */
}

/* The ring's last byte is in it; its end, and everything past (where the
 * controller's list could be), is not, wrapping included. */
static void test_offsets_past_the_ring_are_refused(void) {
    KTEST_CHECK(pcmcheck_offset_in_ring(0u, 7680u));
    KTEST_CHECK(pcmcheck_offset_in_ring(7679u, 7680u));
    KTEST_CHECK(!pcmcheck_offset_in_ring(7680u, 7680u));
    KTEST_CHECK(!pcmcheck_offset_in_ring(8192u, 7680u));
    KTEST_CHECK(!pcmcheck_offset_in_ring(0xffffffffffffffffull, 7680u));
    KTEST_CHECK(!pcmcheck_offset_in_ring(0u, 0u)); /* no ring set up */
}

int main(void) {
    KTEST_RUN(test_the_shapes_a_server_asks_for);
    KTEST_RUN(test_hostile_shapes_are_refused);
    KTEST_RUN(test_the_rates_the_jack_gives);
    KTEST_RUN(test_hostile_rates_are_refused);
    KTEST_RUN(test_offsets_past_the_ring_are_refused);
    return ktest_failures();
}
