/* runner: a program drawn to its end with nobody watching. */
#include "runner.h"

#include "check.h"

static struct turtle turtle;
static struct turtle_segment segment[64];

static void test_it_draws(void) {
    struct logo_error e;
    turtle_begin(&turtle, segment, 64);
    CHECK(runner_draw(STYLE_CLASSIC, "repeat 4 [fd 10 rt 90] print 5 wait 600", &turtle, &e) && turtle.segments == 4);
    CHECK((runner_program()->facts & FACT_LOOP) != 0);
    turtle_begin(&turtle, segment, 64);
    CHECK(runner_draw(STYLE_C, "repeat (3) { move_turtle(10); turn_right(120); }", &turtle, &e) && turtle.segments == 3);
}

static void test_it_says_why_not(void) {
    struct logo_error e;
    turtle_begin(&turtle, segment, 64);
    CHECK(!runner_draw(STYLE_CLASSIC, "fd", &turtle, &e) && e.kind == LOGO_E_MISSING_INPUT);
    CHECK(!runner_draw(STYLE_C, "while (1) { }", &turtle, &e) && e.kind == LOGO_E_TOO_MANY_STEPS && e.style == STYLE_C);
    CHECK(!runner_draw(STYLE_CLASSIC, "repeat 100 [fd 1 rt 3]", &turtle, &e) && e.kind == LOGO_E_TOO_MANY_LINES);
}

int main(void) {
    RUN(test_it_draws);
    RUN(test_it_says_why_not);
    return check_failures != 0;
}
