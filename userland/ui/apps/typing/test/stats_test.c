/* stats: speed, accuracy, passing, stars and the clock, with nothing typed and no time among the cases. */
#include "stats.h"

#include <string.h>

#include "check.h"

static void test_speed(void) {
    CHECK(stats_wpm(250, 60000) == 50 && stats_wpm(100, 30000) == 40 && stats_wpm(5, 60000) == 1);
    CHECK(stats_wpm(4, 60000) == 0);
}

static void test_speed_with_no_time_or_no_keys(void) {
    CHECK(stats_wpm(100, 0) == 0 && stats_wpm(100, -5) == 0 && stats_wpm(0, 60000) == 0 && stats_wpm(0, 0) == 0);
    CHECK(stats_wpm(UINT32_MAX, 1) == STATS_WPM_MOST && stats_wpm(50, 1) == STATS_WPM_MOST);
}

static void test_accuracy(void) {
    CHECK(stats_accuracy(94, 6) == 94 && stats_accuracy(10, 0) == 100 && stats_accuracy(0, 10) == 0);
    CHECK(stats_accuracy(199, 1) == 99); /* rounded down: 99.5 is not yet 100 */
}

static void test_accuracy_with_no_keys_and_huge_counts(void) {
    CHECK(stats_accuracy(0, 0) == 0);
    CHECK(stats_accuracy(UINT32_MAX, UINT32_MAX) == 50 && stats_accuracy(UINT32_MAX, 0) == 100);
}

static void test_passing(void) {
    CHECK(stats_passed(94, 10, 10) && stats_passed(100, 60, 10));
    CHECK(!stats_passed(93, 60, 10) && !stats_passed(100, 9, 10) && !stats_passed(0, 0, 8));
}

static void test_stars(void) {
    CHECK(stats_stars(94, 10, 10) == 1 && stats_stars(97, 15, 10) == 2 && stats_stars(99, 20, 10) == 3);
    CHECK(stats_stars(99, 14, 10) == 1 && stats_stars(98, 30, 10) == 2 && stats_stars(100, 19, 10) == 2);
    CHECK(stats_stars(93, 99, 10) == 0 && stats_stars(100, 9, 10) == 0);
}

static void test_the_clock(void) {
    char out[STATS_CLOCK_ROOM];
    stats_clock(65000, out);
    CHECK(strcmp(out, "1:05") == 0);
    stats_clock(999, out);
    CHECK(strcmp(out, "0:00") == 0);
    stats_clock(-4000, out);
    CHECK(strcmp(out, "0:00") == 0);
    stats_clock(INT64_MAX, out);
    CHECK(strcmp(out, "99:59") == 0);
}

int main(void) {
    RUN(test_speed);
    RUN(test_speed_with_no_time_or_no_keys);
    RUN(test_accuracy);
    RUN(test_accuracy_with_no_keys_and_huge_counts);
    RUN(test_passing);
    RUN(test_stars);
    RUN(test_the_clock);
    return check_failures != 0;
}
