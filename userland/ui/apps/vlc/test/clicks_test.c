/* clicks_test — one click or two on rio-vlc's picture. */
#include "clicks.h"

#include "check.h"

static void test_a_double_click(void) {
    struct clicks c = {0};
    CHECK(clicks_press(&c, 1000, 100, 100) == CLICKS_WAITS);
    CHECK(!clicks_single_due(&c, 1399));                       /* it may yet be a double click */
    CHECK(clicks_press(&c, 1399, 106, 94) == CLICKS_DOUBLE);   /* the last moment, the farthest place */
    CHECK(!clicks_single_due(&c, 5000));                       /* nothing waits after it: the film was never paused */
    CHECK(clicks_press(&c, 5001, 106, 94) == CLICKS_WAITS);    /* a third press begins again */
}

static void test_a_single_click(void) {
    struct clicks c = {0};
    CHECK(!clicks_single_due(&c, 0)); /* no press: nothing due */
    CHECK(clicks_press(&c, 1000, 100, 100) == CLICKS_WAITS);
    CHECK(!clicks_single_due(&c, 1200));
    CHECK(clicks_single_due(&c, 1400));
    CHECK(!clicks_single_due(&c, 1500)); /* said once */
}

static void test_two_presses_that_are_not_a_double_click(void) {
    struct clicks c = {0};
    CHECK(clicks_press(&c, 1000, 100, 100) == CLICKS_WAITS);
    CHECK(clicks_press(&c, 1100, 107, 100) == CLICKS_SINGLE_THEN_WAITS); /* too far: the first was a click by itself */
    CHECK(clicks_press(&c, 1200, 107, 93) == CLICKS_SINGLE_THEN_WAITS);  /* too far the other way */
    CHECK(clicks_press(&c, 1600, 107, 93) == CLICKS_SINGLE_THEN_WAITS);  /* too late, and nobody asked meanwhile */
    CHECK(clicks_single_due(&c, 2000));                                   /* the last one is a click too */
    CHECK(clicks_press(&c, 2001, 107, 93) == CLICKS_WAITS);
}

int main(void) {
    test_a_double_click();
    test_a_single_click();
    test_two_presses_that_are_not_a_double_click();
    return failures != 0;
}
