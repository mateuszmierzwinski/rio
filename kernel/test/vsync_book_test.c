#include "core/vsync_book.h"

#include "ktest.h"

#define P 16666667ull /* 60 Hz */

static void test_steady_vsyncs_lose_nothing(void) {
    struct vsync_book b;
    vsync_book_init(&b, P);
    KTEST_CHECK(vsync_book_vsync(&b, 1000u, false) == 0u);
    for (uint64_t i = 1; i <= 600u; i++) {
        KTEST_CHECK(vsync_book_vsync(&b, 1000u + i * P + (i % 3u) * 20000u, false) == 1u);
    }
    KTEST_CHECK(b.vsyncs == 601u && b.lost == 0u && b.first_lost_ns == 0u);
    KTEST_CHECK(b.shortest_ns > P - 50000u && b.longest_ns < P + 50000u);
}

static void test_a_missing_vsync_is_counted_lost(void) {
    struct vsync_book b;
    vsync_book_init(&b, P);
    (void)vsync_book_vsync(&b, 1000u, false);
    KTEST_CHECK(vsync_book_vsync(&b, 1000u + 3u * P, false) == 3u);
    KTEST_CHECK(b.lost == 2u);
    KTEST_CHECK(b.first_lost_ns == 1000u + 3u * P && b.last_lost_ns == b.first_lost_ns);
    /* 1.6 periods rounds to 2: one lost, never zero for a gap past 1.5 */
    KTEST_CHECK(vsync_book_vsync(&b, 1000u + 3u * P + P * 16u / 10u, false) == 2u);
    KTEST_CHECK(b.lost == 3u && b.last_lost_ns > b.first_lost_ns);
}

static void test_a_flip_is_taken_or_late(void) {
    struct vsync_book b;
    vsync_book_init(&b, P);
    (void)vsync_book_vsync(&b, 1000u, false);
    vsync_book_flip(&b);
    (void)vsync_book_vsync(&b, 1000u + P, false);
    vsync_book_flip(&b);
    (void)vsync_book_vsync(&b, 1000u + 2u * P, true);
    (void)vsync_book_vsync(&b, 1000u + 3u * P, false); /* no flip waiting: nothing judged */
    KTEST_CHECK(b.flips == 2u && b.taken == 1u && b.late == 1u);
}

static void test_a_restart_forgets_the_gap_and_the_flip(void) {
    struct vsync_book b;
    vsync_book_init(&b, P);
    (void)vsync_book_vsync(&b, 1000u, false);
    vsync_book_flip(&b);
    vsync_book_restart(&b);
    KTEST_CHECK(vsync_book_vsync(&b, 1000u + 500u * P, true) == 0u);
    KTEST_CHECK(b.lost == 0u && b.late == 0u && b.taken == 0u && b.flips == 1u);
}

static void test_time_going_back_is_not_a_frame(void) {
    struct vsync_book b;
    vsync_book_init(&b, P);
    (void)vsync_book_vsync(&b, 5u * P, false);
    KTEST_CHECK(vsync_book_vsync(&b, 4u * P, false) == 0u);
    KTEST_CHECK(b.lost == 0u);
}

/* A timer's vsyncs keep the mode's beat, and a pause is not made up for. */
static void test_virtual_vsyncs_keep_the_beat(void) {
    KTEST_CHECK(vsync_book_next_virtual(0u, 5000u, P) == 5000u + P);
    KTEST_CHECK(vsync_book_next_virtual(1000u, 1000u + P / 2u, P) == 1000u + P);
    KTEST_CHECK(vsync_book_next_virtual(1000u, 1000u + P, P) == 1000u + 2u * P);
    KTEST_CHECK(vsync_book_next_virtual(1000u, 1000u + 90u * P + 7u, P) == 1000u + 91u * P + 7u);
}

int main(void) {
    test_virtual_vsyncs_keep_the_beat();
    KTEST_RUN(test_steady_vsyncs_lose_nothing);
    KTEST_RUN(test_a_missing_vsync_is_counted_lost);
    KTEST_RUN(test_a_flip_is_taken_or_late);
    KTEST_RUN(test_a_restart_forgets_the_gap_and_the_flip);
    KTEST_RUN(test_time_going_back_is_not_a_frame);
    return ktest_failures();
}
