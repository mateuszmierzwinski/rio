/* machine: a run in slices, and every bound that ends a run with a message. */
#include "machine.h"

#include "check.h"
#include "ran.h"

/* A program made ready to run, not yet run. */
static bool ready(enum logo_style style, const char *text) {
    logo_program_reset(&ran_program);
    turtle_begin(&ran_turtle, ran_segments, TURTLE_SEGMENTS_MAX);
    logo_machine_begin(&ran_machine, &ran_program, &ran_turtle, 7u);
    if (!logo_compile_as(style, &ran_program, NULL, text, &ran_error)) {
        return false;
    }
    logo_start(&ran_machine);
    return true;
}

static void test_a_slice_does_no_more_than_asked(void) {
    CHECK(ready(STYLE_CLASSIC, "repeat 1000 [fd 1 bk 1]"));
    CHECK(logo_run(&ran_machine, 100, false) == LOGO_PAUSED && ran_machine.steps == 100);
    CHECK(logo_run(&ran_machine, 50, false) == LOGO_PAUSED && ran_machine.steps == 150);
    CHECK(logo_run(&ran_machine, 0, false) == LOGO_PAUSED && ran_machine.steps == 150);
    while (logo_run(&ran_machine, 1000, false) == LOGO_PAUSED) {
    }
    CHECK(logo_run(&ran_machine, 1000, false) == LOGO_DONE && logo_run(&ran_machine, 1000, false) == LOGO_DONE);
}

static void test_watching_comes_back_at_every_move(void) {
    CHECK(ready(STYLE_CLASSIC, "fd 10 rt 90 pu fd 10"));
    CHECK(logo_run(&ran_machine, 1000, true) == LOGO_MOVED && ran_turtle.y == 10.0 && ran_turtle.heading == 0.0);
    CHECK(logo_run(&ran_machine, 1000, true) == LOGO_MOVED && ran_turtle.heading == 90.0);
    CHECK(logo_run(&ran_machine, 1000, true) == LOGO_MOVED && ran_turtle.x == 10.0); /* lifting the pen is nothing to look at */
    CHECK(logo_run(&ran_machine, 1000, true) == LOGO_DONE);
}

static void test_wait_hands_back_the_ticks(void) {
    CHECK(ready(STYLE_CLASSIC, "wait 30 fd 1 wait 100000 wait 0 wait -5"));
    CHECK(logo_run(&ran_machine, 1000, false) == LOGO_WAITING && ran_machine.waiting == 30);
    CHECK(logo_run(&ran_machine, 1000, false) == LOGO_WAITING && ran_machine.waiting == (uint32_t)LOGO_WAIT_MAX);
    CHECK(logo_run(&ran_machine, 1000, false) == LOGO_DONE);
}

static void test_printing_waits_to_be_taken(void) {
    uint32_t pauses = 0;
    enum logo_status status;
    CHECK(ready(STYLE_CLASSIC, "repeat 2000 [print 1234567]"));
    ran_printed[0] = '\0';
    while ((status = logo_run(&ran_machine, 1000000, false)) == LOGO_PAUSED) {
        CHECK(ran_machine.out_n > 0 && ran_machine.out_n < LOGO_OUT_MAX);
        ran_machine.out_n = 0;
        pauses++;
    }
    CHECK(status == LOGO_DONE && pauses > 10); /* 16000 bytes through a buffer of 1024: handed over in pieces, none lost */
}

static void test_an_endless_loop_meets_the_step_bound(void) {
    CHECK(ran_classic("to forever forever2 end to forever2 fd 1 bk 1 forever end repeat 99999999 [repeat 99999999 [make \"a 1]]") ==
          LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_machine.steps <= LOGO_STEPS_MAX + 1u);
    CHECK(ran_c("while (1) { }") == LOGO_E_TOO_MANY_STEPS && ran_c("for (;;) { int a = 1; }") == LOGO_E_TOO_MANY_STEPS);
    CHECK(logo_run(&ran_machine, 10, false) == LOGO_FAILED); /* a failed run stays failed */
}

static void test_endless_recursion_meets_the_depth_bound(void) {
    CHECK(ran_classic("to down :n down :n + 1 end down 1") == LOGO_E_TOO_DEEP && strcmp(ran_error.word, "down") == 0);
    CHECK(ran_machine.frames <= LOGO_FRAMES_MAX);
    CHECK(ran_c("void f() { f(); } f();") == LOGO_E_TOO_DEEP && ran_c("int g(int n) { return g(n + 1); } print(g(1));") == LOGO_E_TOO_DEEP);
    CHECK(ran_classic("to ok :n if :n = 0 [stop] ok :n - 1 end ok 150") == LOGO_FINE); /* deep, but it ends */
}

static void test_numbers_that_are_none(void) {
    CHECK(ran_classic("print 1 / 0") == LOGO_E_DIVIDE_BY_ZERO && ran_c("print(1 % 0);") == LOGO_E_DIVIDE_BY_ZERO);
    CHECK(ran_c("int a = 0; print(5 / a);") == LOGO_E_DIVIDE_BY_ZERO);
    CHECK(ran_classic("print sqrt -1") == LOGO_E_BAD_NUMBER);
    CHECK(ran_classic("make \"n 10 repeat 400 [make \"n :n * :n]") == LOGO_E_BAD_NUMBER); /* past what numbers hold */
    CHECK(ran_classic("fd \"hello") == LOGO_E_NOT_A_NUMBER && strcmp(ran_error.word, "hello") == 0);
    CHECK(ran_classic("print [a b] + 1") == LOGO_E_NOT_A_NUMBER && ran_classic("repeat \"x [fd 1]") == LOGO_E_NOT_A_NUMBER);
    CHECK(ran_classic("fd 1e9 * 0 + 999999999999999") == LOGO_E_NUMBER_WITH_LETTERS); /* 1e9 is no number here */
    CHECK(ran_classic("fd 999999999999 * 999999999999") == LOGO_E_BAD_NUMBER);
    CHECK(ran_classic("fd 99999999 fd 99999999 rt 99999999") == LOGO_FINE && ran_turtle.y <= TURTLE_REACH); /* absurd, clamped */
}

static void test_the_picture_is_bounded(void) {
    CHECK(ran_classic("repeat 30000 [fd 1 rt 1]") == LOGO_E_TOO_MANY_LINES && ran_turtle.segments == TURTLE_SEGMENTS_MAX);
    CHECK(ran_classic("repeat 30000 [fd 5 bk 5]") == LOGO_FINE && ran_turtle.segments == 1); /* the same line: kept once */
}

static void test_values_kept_are_bounded(void) {
    CHECK(ran_classic("to deep :n repeat 2 [deep :n] end deep 1") == LOGO_E_TOO_DEEP);
    CHECK(ran_c("void f(int a, int b, int c, int d, int e, int g, int h, int i) { int z[1]; }") == LOGO_E_NOT_IN_THIS_C);
    CHECK(ran_c("int f(int a) { int b = a; int c = b; return f(c) + f(b) + f(a); } print(f(1));") == LOGO_E_TOO_DEEP);
}

static void test_a_machine_with_no_program_is_done(void) {
    logo_program_reset(&ran_program);
    logo_machine_begin(&ran_machine, &ran_program, &ran_turtle, 0);
    logo_start(&ran_machine);
    CHECK(logo_run(&ran_machine, 100, true) == LOGO_DONE && ran_machine.seed != 0);
}

static void test_random_stays_below(void) {
    CHECK(ran_classic("repeat 500 [make \"r random 6 if :r > 5 [print \"high] if :r < 0 [print \"low]]") == LOGO_FINE);
    CHECK(ran_printed[0] == '\0');
    CHECK(ran_classic("make \"sum 0 repeat 100 [make \"sum :sum + random 2] if :sum = 0 [print \"never] if :sum = 100 [print \"always]") == LOGO_FINE);
    CHECK(ran_printed[0] == '\0'); /* both of 0 and 1 came up */
}

int main(void) {
    RUN(test_a_slice_does_no_more_than_asked);
    RUN(test_watching_comes_back_at_every_move);
    RUN(test_wait_hands_back_the_ticks);
    RUN(test_printing_waits_to_be_taken);
    RUN(test_an_endless_loop_meets_the_step_bound);
    RUN(test_endless_recursion_meets_the_depth_bound);
    RUN(test_numbers_that_are_none);
    RUN(test_the_picture_is_bounded);
    RUN(test_values_kept_are_bounded);
    RUN(test_a_machine_with_no_program_is_done);
    RUN(test_random_stays_below);
    return check_failures != 0;
}
