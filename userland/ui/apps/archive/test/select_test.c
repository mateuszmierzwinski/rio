#include "check.h"
#include "select.h"

static uint32_t count_on(const struct selection *s) {
    uint32_t on = 0;
    for (uint32_t row = 0; row < s->rows; row++) {
        on += selection_has(s, row) ? 1u : 0u;
    }
    return on;
}

static void test_a_plain_click_selects_one(void) {
    struct selection s = {0};
    CHECK(selection_over(&s, 10));
    selection_click(&s, 3, false, false);
    selection_click(&s, 7, false, false);
    CHECK(s.count == 1 && selection_has(&s, 7) && !selection_has(&s, 3) && count_on(&s) == 1);
    selection_free(&s);
}

static void test_control_adds_and_takes_away(void) {
    struct selection s = {0};
    CHECK(selection_over(&s, 10));
    selection_click(&s, 1, false, false);
    selection_click(&s, 4, true, false);
    selection_click(&s, 8, true, false);
    CHECK(s.count == 3 && count_on(&s) == 3);
    selection_click(&s, 4, true, false);
    CHECK(s.count == 2 && !selection_has(&s, 4) && selection_has(&s, 1) && selection_has(&s, 8));
    selection_free(&s);
}

static void test_shift_selects_a_range(void) {
    struct selection s = {0};
    CHECK(selection_over(&s, 10));
    selection_click(&s, 6, false, false);
    selection_click(&s, 2, false, true);
    CHECK(s.count == 5 && selection_has(&s, 2) && selection_has(&s, 6) && !selection_has(&s, 7));
    selection_click(&s, 8, false, true); /* from the same anchor, the other way */
    CHECK(s.count == 3 && selection_has(&s, 6) && selection_has(&s, 8) && !selection_has(&s, 2));
    selection_click(&s, 0, true, true); /* with Control the range is added */
    CHECK(s.count == 9 && !selection_has(&s, 9));
    selection_free(&s);
}

static void test_all_and_none(void) {
    struct selection s = {0};
    CHECK(selection_over(&s, 4));
    selection_all(&s);
    CHECK(s.count == 4 && count_on(&s) == 4);
    selection_none(&s);
    CHECK(s.count == 0 && count_on(&s) == 0);
    selection_free(&s);
}

static void test_rows_past_the_end_do_nothing(void) {
    struct selection s = {0};
    CHECK(selection_over(&s, 3));
    selection_click(&s, 3, false, false);
    selection_click(&s, 4000000000u, true, true);
    CHECK(s.count == 0 && !selection_has(&s, 3) && !selection_has(&s, 4000000000u));
    selection_free(&s);
}

static void test_over_no_rows(void) {
    struct selection s = {0};
    CHECK(selection_over(&s, 0) && s.rows == 0);
    selection_all(&s);
    selection_click(&s, 0, false, true);
    CHECK(s.count == 0 && !selection_has(&s, 0));
    CHECK(selection_over(&s, 5) && s.count == 0);
    selection_click(&s, 2, false, false);
    CHECK(selection_over(&s, 2) && s.count == 0 && !selection_has(&s, 1));
    selection_free(&s);
}

int main(void) {
    RUN(test_a_plain_click_selects_one);
    RUN(test_control_adds_and_takes_away);
    RUN(test_shift_selects_a_range);
    RUN(test_all_and_none);
    RUN(test_rows_past_the_end_do_nothing);
    RUN(test_over_no_rows);
    return check_failures != 0;
}
