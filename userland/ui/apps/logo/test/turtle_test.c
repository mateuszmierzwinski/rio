/* turtle: where it goes, what it draws, and the bounds no number gets past. */
#include "turtle.h"

#include <math.h>

#include "check.h"

static struct turtle t;
static struct turtle_segment segment[8];

static void begin(void) {
    turtle_begin(&t, segment, 8);
}

static bool at(double x, double y) {
    return fabs(t.x - x) < 1e-6 && fabs(t.y - y) < 1e-6;
}

static void test_a_new_turtle(void) {
    begin();
    CHECK(at(0, 0) && t.heading == 0.0 && t.pen_down && t.shown && t.segments == 0 && t.size == 2);
}

static void test_walking_and_turning(void) {
    begin();
    CHECK(turtle_forward(&t, 100) && at(0, 100) && t.segments == 1);
    turtle_turn(&t, 90);
    CHECK(turtle_forward(&t, 50) && at(50, 100) && segment[1].x1 == 0.0f && segment[1].x2 == 50.0f);
    turtle_turn(&t, -450);
    CHECK(t.heading == 0.0);
    turtle_face(&t, -90);
    CHECK(t.heading == 270.0 && turtle_forward(&t, -10) && at(60, 100));
}

static void test_the_pen_up_draws_nothing(void) {
    begin();
    t.pen_down = false;
    CHECK(turtle_forward(&t, 100) && turtle_go(&t, 5, 5) && turtle_home(&t) && t.segments == 0 && at(0, 0));
}

static void test_a_line_walked_again_is_kept_once(void) {
    begin();
    CHECK(turtle_forward(&t, 50) && turtle_forward(&t, -50) && turtle_forward(&t, 50) && turtle_forward(&t, -50));
    CHECK(t.segments == 1);
    t.colour = 0xff0000u;
    CHECK(turtle_forward(&t, 50) && t.segments == 2); /* another colour is another line */
    CHECK(turtle_forward(&t, 0) && t.segments == 2);  /* no step, no line */
}

static void test_the_list_is_bounded(void) {
    begin();
    for (int i = 0; i < 8; i++) {
        turtle_turn(&t, 45);
        CHECK(turtle_forward(&t, 10));
    }
    turtle_turn(&t, 10);
    CHECK(!turtle_forward(&t, 10) && t.segments == 8); /* full: said, and the turtle moved all the same */
    CHECK(!turtle_fill(&t));
    turtle_clean(&t);
    CHECK(t.segments == 0 && t.wiped == 1 && turtle_fill(&t) && segment[0].mark == MARK_FILL);
}

static void test_no_number_breaks_it(void) {
    begin();
    CHECK(turtle_forward(&t, 1e300) && at(0, TURTLE_STEP_MAX));
    CHECK(turtle_forward(&t, 1e300) && turtle_forward(&t, 1e300) && at(0, TURTLE_REACH)); /* never past the reach */
    CHECK(turtle_forward(&t, NAN) && at(0, TURTLE_REACH));
    CHECK(turtle_go(&t, -INFINITY, INFINITY) && at(-TURTLE_REACH, TURTLE_REACH));
    CHECK(turtle_go(&t, NAN, NAN) && at(0, 0));
    turtle_turn(&t, INFINITY), turtle_turn(&t, NAN), turtle_face(&t, 1e300);
    CHECK(t.heading >= 0.0 && t.heading < 360.0);
    turtle_pen_size(&t, 1e9);
    CHECK(t.size == TURTLE_PEN_MAX);
    turtle_pen_size(&t, -4);
    CHECK(t.size == 1);
    turtle_pen_size(&t, NAN);
    CHECK(t.size == 1);
}

int main(void) {
    RUN(test_a_new_turtle);
    RUN(test_walking_and_turning);
    RUN(test_the_pen_up_draws_nothing);
    RUN(test_a_line_walked_again_is_kept_once);
    RUN(test_the_list_is_bounded);
    RUN(test_no_number_breaks_it);
    return check_failures != 0;
}
