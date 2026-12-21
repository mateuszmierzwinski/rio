#include "core/hotplug.h"

#include "ktest.h"

/* Feeds `level` until one reading short of the streak: nothing may change. */
static void disagree_short_of_the_streak(struct hotplug *h, bool level) {
    for (uint32_t i = 1; i < HOTPLUG_STREAK; i++) {
        KTEST_CHECK(hotplug_step(h, level) == HOTPLUG_SAME);
    }
}

static void test_a_steady_line_changes_nothing(void) {
    struct hotplug h;
    hotplug_init(&h, true);
    for (int i = 0; i < 10; i++) {
        KTEST_CHECK(hotplug_step(&h, true) == HOTPLUG_SAME);
    }
    KTEST_CHECK(h.present);
}

static void test_an_unplug_is_taken_after_the_streak(void) {
    struct hotplug h;
    hotplug_init(&h, true);
    disagree_short_of_the_streak(&h, false);
    KTEST_CHECK(h.present);
    KTEST_CHECK(hotplug_step(&h, false) == HOTPLUG_UNPLUGGED);
    KTEST_CHECK(!h.present);
    KTEST_CHECK(hotplug_step(&h, false) == HOTPLUG_SAME);
}

static void test_a_plug_is_taken_after_the_streak(void) {
    struct hotplug h;
    hotplug_init(&h, false);
    disagree_short_of_the_streak(&h, true);
    KTEST_CHECK(hotplug_step(&h, true) == HOTPLUG_PLUGGED);
    KTEST_CHECK(h.present);
}

/* A monitor that drops the line for one reading as it wakes is not unplugged. */
static void test_a_bounce_is_not_a_change(void) {
    struct hotplug h;
    hotplug_init(&h, true);
    for (int i = 0; i < 20; i++) {
        KTEST_CHECK(hotplug_step(&h, i % 2 == 0) == HOTPLUG_SAME);
    }
    KTEST_CHECK(h.present);
}

static void test_an_agreeing_reading_forgets_the_disagreement(void) {
    struct hotplug h;
    hotplug_init(&h, false);
    disagree_short_of_the_streak(&h, true);
    KTEST_CHECK(hotplug_step(&h, false) == HOTPLUG_SAME);
    disagree_short_of_the_streak(&h, true);
    KTEST_CHECK(!h.present);
}

int main(void) {
    KTEST_RUN(test_a_steady_line_changes_nothing);
    KTEST_RUN(test_an_unplug_is_taken_after_the_streak);
    KTEST_RUN(test_a_plug_is_taken_after_the_streak);
    KTEST_RUN(test_a_bounce_is_not_a_change);
    KTEST_RUN(test_an_agreeing_reading_forgets_the_disagreement);
    return ktest_failures();
}
