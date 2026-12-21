#include "core/lzblock.h"

#include <stdlib.h>
#include <string.h>

#include "ktest.h"

#define CANARY 0xa5u

static uint32_t table[LZB_TABLE_ENTRIES];

/* Compresses and decompresses `n` bytes; the round trip must be exact, the
 * output within the bound, and nothing written past either buffer. Returns
 * the compressed size. */
static size_t round_trip(const uint8_t *src, size_t n) {
    size_t cap = LZB_BOUND(n);
    uint8_t *packed = malloc(cap + 1u);
    uint8_t *back = malloc(n + 1u);
    size_t got;
    packed[cap] = CANARY;
    back[n] = CANARY;
    got = lzb_compress(src, n, packed, cap, table);
    KTEST_CHECK(got != 0u && got <= cap);
    KTEST_CHECK(packed[cap] == CANARY);
    KTEST_CHECK(lzb_decompress(packed, got, back, n) == 0);
    KTEST_CHECK(n == 0u || memcmp(src, back, n) == 0);
    KTEST_CHECK(back[n] == CANARY);
    free(packed);
    free(back);
    return got;
}

static void fill_random(uint8_t *p, size_t n, uint32_t seed) {
    for (size_t i = 0; i < n; i++) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        p[i] = (uint8_t)seed;
    }
}

static void test_zeroes_shrink_to_almost_nothing(void) {
    uint8_t *z = calloc(1, 1u << 20);
    KTEST_CHECK(round_trip(z, 4096u) < 64u);
    KTEST_CHECK(round_trip(z, 1u << 20) < 8192u);
    free(z);
}

static void test_random_round_trips_within_the_bound(void) {
    uint8_t *r = malloc(1u << 20);
    fill_random(r, 1u << 20, 12345u);
    KTEST_CHECK(round_trip(r, 1u << 20) > (1u << 20));
    free(r);
}

/* A page like the kernel's: pointers into one region, small counters, zeroes. */
static void test_a_page_of_pointers_shrinks(void) {
    uint64_t page[512] = {0};
    for (uint32_t i = 0; i < 512u; i += 4u) {
        page[i] = 0xffffffc000200000ull + (uint64_t)i * 64u;
        page[i + 1u] = i;
    }
    KTEST_CHECK(round_trip((const uint8_t *)page, sizeof page) < sizeof page / 2u);
}

static void test_every_small_size_round_trips(void) {
    uint8_t text[300];
    for (size_t i = 0; i < sizeof text; i++) {
        text[i] = (uint8_t)"the quick brown fox "[i % 20u];
    }
    for (size_t n = 0; n <= sizeof text; n++) {
        (void)round_trip(text, n);
    }
}

/* Long literal runs and long matches: counts past 15 and past 15 + 255. */
static void test_long_counts_round_trip(void) {
    uint8_t *b = malloc(4096u);
    fill_random(b, 600u, 7u);      /* 600 literals */
    memset(b + 600, 'x', 3000u);   /* one long match */
    fill_random(b + 3600, 496u, 9u);
    (void)round_trip(b, 4096u);
    free(b);
}

/* A block made by hand from the format's description, not by our compressor:
 * "abc", a match 3 back of 9, then the last literals. */
static const uint8_t by_hand[] = {0x35, 'a', 'b', 'c', 0x03, 0x00, 0x50, 'x', 'y', 'z', 'w', '1'};

static void test_a_block_made_by_hand_decodes(void) {
    uint8_t out[17];
    KTEST_CHECK(lzb_decompress(by_hand, sizeof by_hand, out, sizeof out) == 0);
    KTEST_CHECK(memcmp(out, "abcabcabcabcxyzw1", 17u) == 0);
}

/* Exactly `want` or nothing: one byte short or over is refused. */
static void test_the_wrong_size_is_refused(void) {
    uint8_t out[18];
    KTEST_CHECK(lzb_decompress(by_hand, sizeof by_hand, out, 16u) != 0);
    KTEST_CHECK(lzb_decompress(by_hand, sizeof by_hand, out, 18u) != 0);
}

static void test_every_truncation_is_refused(void) {
    uint8_t out[17];
    for (size_t n = 0; n < sizeof by_hand; n++) {
        KTEST_CHECK(lzb_decompress(by_hand, n, out, sizeof out) != 0);
    }
}

static void test_hostile_offsets_are_refused(void) {
    uint8_t out[64];
    const uint8_t zero_offset[] = {0x10, 'a', 0x00, 0x00, 0x00};
    const uint8_t before_start[] = {0x10, 'a', 0x02, 0x00, 0x00};
    const uint8_t match_first[] = {0x00, 0x01, 0x00, 0x00};
    KTEST_CHECK(lzb_decompress(zero_offset, sizeof zero_offset, out, 5u) != 0);
    KTEST_CHECK(lzb_decompress(before_start, sizeof before_start, out, 5u) != 0);
    KTEST_CHECK(lzb_decompress(match_first, sizeof match_first, out, 4u) != 0);
}

/* Counts that claim more than the output takes, and a count that never ends. */
static void test_hostile_counts_are_refused(void) {
    uint8_t out[64];
    uint8_t long_literals[40];
    uint8_t long_match[] = {0x1f, 'a', 0x01, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00};
    memset(long_literals, 0xff, sizeof long_literals);
    long_literals[0] = 0xf0;
    KTEST_CHECK(lzb_decompress(long_literals, sizeof long_literals, out, sizeof out) != 0);
    KTEST_CHECK(lzb_decompress(long_match, sizeof long_match, out, sizeof out) != 0);
}

/* Room too small: 0, and not one byte written past it. */
static void test_a_full_output_says_zero(void) {
    uint8_t src[4096], dst[101];
    fill_random(src, sizeof src, 3u);
    dst[100] = CANARY;
    KTEST_CHECK(lzb_compress(src, sizeof src, dst, 100u, table) == 0u);
    KTEST_CHECK(dst[100] == CANARY);
}

int main(void) {
    KTEST_RUN(test_zeroes_shrink_to_almost_nothing);
    KTEST_RUN(test_random_round_trips_within_the_bound);
    KTEST_RUN(test_a_page_of_pointers_shrinks);
    KTEST_RUN(test_every_small_size_round_trips);
    KTEST_RUN(test_long_counts_round_trip);
    KTEST_RUN(test_a_block_made_by_hand_decodes);
    KTEST_RUN(test_the_wrong_size_is_refused);
    KTEST_RUN(test_every_truncation_is_refused);
    KTEST_RUN(test_hostile_offsets_are_refused);
    KTEST_RUN(test_hostile_counts_are_refused);
    KTEST_RUN(test_a_full_output_says_zero);
    return ktest_failures();
}
