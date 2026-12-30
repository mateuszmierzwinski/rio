/* figure: a drawing tidied, placed and measured. */
#include "figure.h"

#include <math.h>

#include "check.h"

static struct figure f, g;
static struct turtle t;
static struct turtle_segment segment[1024];

static void begin(void) {
    turtle_begin(&t, segment, 1024);
}

static void square(double side) {
    for (int i = 0; i < 4; i++) {
        (void)turtle_forward(&t, side);
        turtle_turn(&t, 90);
    }
}

static void test_pieces_of_a_line_become_one(void) {
    begin();
    (void)turtle_forward(&t, 30), (void)turtle_forward(&t, 30), (void)turtle_forward(&t, 40);
    figure_from(&f, t.segment, t.segments);
    CHECK(f.lines == 1 && fabs(f.line[0].y1) < 0.01 && fabs(f.line[0].y2 - 100.0) < 0.01 && !f.cut);
}

static void test_a_line_drawn_twice_or_overlapping_is_one(void) {
    begin();
    (void)turtle_forward(&t, 100), (void)turtle_forward(&t, -60), (void)turtle_forward(&t, 90);
    figure_from(&f, t.segment, t.segments);
    CHECK(f.lines == 1 && fabs(fmax(f.line[0].y1, f.line[0].y2) - 130.0) < 0.01);
    begin();
    square(50), square(50);
    figure_from(&f, t.segment, t.segments);
    CHECK(f.lines == 4);
}

static void test_lines_that_only_cross_or_run_beside_stay_apart(void) {
    begin();
    (void)turtle_forward(&t, 100);
    t.pen_down = false, (void)turtle_go(&t, -50, 50), t.pen_down = true;
    (void)turtle_go(&t, 50, 50); /* crosses the first */
    t.pen_down = false, (void)turtle_go(&t, 3, 0), t.pen_down = true;
    (void)turtle_go(&t, 3, 100); /* beside the first, three steps away */
    t.pen_down = false, (void)turtle_go(&t, 0, 105), t.pen_down = true;
    (void)turtle_go(&t, 0, 150); /* along the first, after a gap of five */
    figure_from(&f, t.segment, t.segments);
    CHECK(f.lines == 4);
}

static void test_a_circle_keeps_its_many_lines(void) {
    begin();
    for (int i = 0; i < 360; i++) {
        (void)turtle_forward(&t, 1);
        turtle_turn(&t, 1);
    }
    figure_from(&f, t.segment, t.segments);
    CHECK(f.lines == 360);
}

static void test_no_lines_and_too_many(void) {
    static struct turtle_segment many[FIGURE_LINES_MAX + 10u];
    struct figure_size size;
    figure_from(&f, NULL, 0);
    CHECK(f.lines == 0 && !figure_measure(&f, &size) && size.length == 0.0 && figure_distance(&f, 0, 0) > 1e20);
    CHECK(figure_apart(&f, &f) == 0.0 && figure_loose_ends(&f, 2.0) == 0);
    for (uint32_t i = 0; i < FIGURE_LINES_MAX + 10u; i++) {
        many[i] = (struct turtle_segment){(float)i * 3.0f, 0, (float)i * 3.0f, 1.0f + (float)(i % 7u), 0, 1, MARK_LINE};
    }
    figure_from(&f, many, FIGURE_LINES_MAX + 10u);
    CHECK(f.cut && f.lines <= FIGURE_LINES_MAX);
    many[0].mark = MARK_FILL;
    many[1] = (struct turtle_segment){5, 5, 5, 5, 0, 1, MARK_LINE};
    figure_from(&f, many, 2);
    CHECK(f.lines == 0); /* a pouring of colour and a line of no length are no lines */
}

static void test_measure(void) {
    struct figure_size size;
    begin();
    square(100);
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_measure(&f, &size) && fabs(size.x - 50.0) < 0.01 && fabs(size.y - 50.0) < 0.01 && fabs(size.length - 400.0) < 0.01);
    CHECK(fabs(size.spread - sqrt(2500.0 + 2500.0 / 3.0)) < 0.01);
}

static void test_place_and_apart(void) {
    begin();
    square(100);
    figure_from(&f, t.segment, t.segments);
    figure_place(&f, &(struct figure_placing){.x = 50, .y = 50, .turn = 90, .scale = 0.5, .flip = true}, &g);
    CHECK(g.lines == 4 && fabs(figure_distance(&g, 25, 0)) < 0.01 && fabs(figure_distance(&g, 0, 0) - 25.0) < 0.01);
    figure_place(&f, &(struct figure_placing){.scale = 1.0}, &g);
    CHECK(figure_apart(&f, &g) < 0.001);
    figure_place(&f, &(struct figure_placing){.x = 10, .scale = 1.0}, &g);
    CHECK(fabs(figure_apart(&f, &g) - 10.0) < 0.01);
    CHECK(fabs(figure_distance(&f, 50, 50) - 50.0) < 0.01 && fabs(figure_distance(&f, 130, 140) - 50.0) < 0.01);
}

static void test_loose_ends(void) {
    begin();
    square(100);
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_loose_ends(&f, 2.0) == 0);
    begin();
    (void)turtle_forward(&t, 100), turtle_turn(&t, 90), (void)turtle_forward(&t, 100), turtle_turn(&t, 90), (void)turtle_forward(&t, 100);
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_loose_ends(&f, 2.0) == 2);
    begin();
    (void)turtle_forward(&t, 100), turtle_turn(&t, 90), (void)turtle_forward(&t, 50), (void)turtle_forward(&t, -100);
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_loose_ends(&f, 2.0) == 3); /* a T: the stem's top touches the bar */
}

static void test_roundness(void) {
    struct figure_round round;
    begin();
    for (int i = 0; i < 36; i++) {
        (void)turtle_forward(&t, 10);
        turtle_turn(&t, 10);
    }
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_roundness(&f, &round) && round.covered == FIGURE_SECTORS && round.unevenness < 0.01);
    CHECK(fabs(round.radius - 57.2) < 0.5 && fabs(round.x - 57.3) < 0.5);
    begin();
    square(100);
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_roundness(&f, &round) && round.unevenness > 0.3);
    begin();
    for (int i = 0; i < 27; i++) {
        (void)turtle_forward(&t, 10);
        turtle_turn(&t, 10);
    }
    figure_from(&f, t.segment, t.segments);
    CHECK(figure_roundness(&f, &round) && round.covered < FIGURE_SECTORS); /* three quarters of a circle */
    figure_from(&f, NULL, 0);
    CHECK(!figure_roundness(&f, &round));
}

int main(void) {
    RUN(test_pieces_of_a_line_become_one);
    RUN(test_a_line_drawn_twice_or_overlapping_is_one);
    RUN(test_lines_that_only_cross_or_run_beside_stay_apart);
    RUN(test_a_circle_keeps_its_many_lines);
    RUN(test_no_lines_and_too_many);
    RUN(test_measure);
    RUN(test_place_and_apart);
    RUN(test_loose_ends);
    RUN(test_roundness);
    return check_failures != 0;
}
