/* The load averages, on the host.
 *
 * A wrong load average does not fault; it reads as a busy or idle machine
 * that is neither. These pin the three properties `uptime` is read for: an
 * idle machine reads zero, a constant load converges to itself, and the
 * one-minute figure moves faster than the fifteen-minute one.
 */
#include "core/loadavg.h"

#include "ktest.h"

/* Samples a constant load for `seconds`, one sample per period. */
static void run(struct loadavg *l, uint32_t runnable, uint32_t seconds) {
    for (uint32_t s = 0; s < seconds; s += 5u) {
        loadavg_sample(l, runnable);
    }
}

static void test_idle_reads_zero(void) {
    struct loadavg l = {{0, 0, 0}};
    run(&l, 0, 3600);
    for (uint32_t i = 0; i < 3u; i++) {
        KTEST_CHECK(loadavg_hundredths(&l, i) == 0);
    }
}

static void test_constant_load_converges_to_itself(void) {
    struct loadavg l = {{0, 0, 0}};
    run(&l, 2, 3u * 3600u);
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t h = loadavg_hundredths(&l, i);
        KTEST_CHECK(h >= 199u && h <= 201u);
    }
}

static void test_short_averages_move_first(void) {
    struct loadavg l = {{0, 0, 0}};
    run(&l, 4, 60);
    /* After one minute of load 4 the one-minute average is ~63 % of the
     * way (1 - 1/e), the others well behind and in order. */
    KTEST_CHECK(loadavg_hundredths(&l, 0) >= 240u && loadavg_hundredths(&l, 0) <= 270u);
    KTEST_CHECK(loadavg_hundredths(&l, 1) < loadavg_hundredths(&l, 0));
    KTEST_CHECK(loadavg_hundredths(&l, 2) < loadavg_hundredths(&l, 1));
}

static void test_load_decays_back_to_zero(void) {
    struct loadavg l = {{0, 0, 0}};
    run(&l, 3, 3600);
    run(&l, 0, 3600);
    KTEST_CHECK(loadavg_hundredths(&l, 0) == 0);
}

static void test_bad_index_is_zero(void) {
    struct loadavg l = {{LOADAVG_ONE, LOADAVG_ONE, LOADAVG_ONE}};
    KTEST_CHECK(loadavg_hundredths(&l, 0) == 100u);
    KTEST_CHECK(loadavg_hundredths(&l, 3) == 0u);
    KTEST_CHECK(loadavg_hundredths(&l, 0xffffffffu) == 0u);
}

int main(void) {
    KTEST_RUN(test_idle_reads_zero);
    KTEST_RUN(test_constant_load_converges_to_itself);
    KTEST_RUN(test_short_averages_move_first);
    KTEST_RUN(test_load_decays_back_to_zero);
    KTEST_RUN(test_bad_index_is_zero);
    return ktest_failures();
}
