/* taskcheck: the drawing judged, not the program. For several tasks: a right
 * answer written three different ways passes, and the near misses fail
 * each with the verdict that lets the tutor help. */
#include "taskcheck.h"

#include <string.h>

#include "check.h"
#include "ran.h"

static struct figure target;
static struct turtle_segment kept[TURTLE_SEGMENTS_MAX];

/* The task's figure made from a model answer. */
static void task(const char *model) {
    CHECK(ran_classic(model) == LOGO_FINE);
    figure_from(&target, ran_turtle.segment, ran_turtle.segments);
}

static enum check_verdict judged(const struct check_spec *spec, enum logo_style style, const char *answer) {
    CHECK(ran(style, answer) == LOGO_FINE);
    return check_drawing(spec, &target, ran_turtle.segment, ran_turtle.segments, &ran_program).verdict;
}

#define SQUARE "repeat 4 [fd 100 rt 90]"
static const struct check_spec any_way = {.measure = MEASURE_FIGURE, .turn = true, .flip = true, .smallest = 0.9f, .largest = 1.1f};
static const struct check_spec upright = {.measure = MEASURE_FIGURE, .flip = true, .smallest = 0.9f, .largest = 1.1f};

static void test_a_square_three_ways(void) {
    task(SQUARE);
    CHECK(judged(&any_way, STYLE_CLASSIC, "fd 100 rt 90 fd 100 rt 90 fd 100 rt 90 fd 100") == CHECK_RIGHT);
    CHECK(judged(&any_way, STYLE_CLASSIC, "pu setxy -200 37 pd lt 17 repeat 4 [bk 50 bk 50 lt 90]") == CHECK_RIGHT); /* elsewhere, turned, backwards, in halves */
    CHECK(judged(&any_way, STYLE_CLASSIC, "setxy 100 0 setxy 100 100 pu setxy 0 0 pd setxy 0 100 setxy 100 100 repeat 8 [fd 0 rt 45]") == CHECK_RIGHT);
    CHECK(judged(&any_way, STYLE_C, "for (int i = 0; i < 8; i++) { move_turtle(100); turn_left(90); }") == CHECK_RIGHT); /* every side twice */
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 4 [fd 104 rt 90]") == CHECK_RIGHT); /* a little larger: inside the task's limits */
}

static void test_a_square_nearly(void) {
    task(SQUARE);
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 3 [fd 100 rt 90]") == CHECK_OPEN);
    CHECK(judged(&any_way, STYLE_CLASSIC, "fd 100 rt 90 fd 100 rt 90 fd 100 rt 90 fd 80") == CHECK_OPEN); /* the last side stops short */
    CHECK(judged(&any_way, STYLE_CLASSIC, "fd 100 rt 90 fd 130 rt 90 fd 100 rt 90 fd 100") == CHECK_OPEN); /* one side too long */
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 4 [fd 100 rt 85]") == CHECK_OPEN);                    /* the wrong turn */
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 3 [fd 100 rt 120]") == CHECK_TOO_FEW_LINES);          /* a triangle instead */
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 2 [fd 100 rt 90 fd 60 rt 90]") == CHECK_WRONG_SHAPE); /* a rectangle */
    CHECK(judged(&any_way, STYLE_CLASSIC, SQUARE " fd 100 rt 30 repeat 3 [fd 100 rt 120]") == CHECK_TOO_MANY_LINES); /* a whole house */
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 4 [fd 50 rt 90]") == CHECK_TOO_SMALL);
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 4 [fd 150 rt 90]") == CHECK_TOO_BIG);
    CHECK(judged(&any_way, STYLE_CLASSIC, "pu fd 100 rt 90") == CHECK_EMPTY);
}

static void test_the_counts_come_with_the_verdict(void) {
    struct check_result r;
    task(SQUARE);
    CHECK(ran_classic("repeat 3 [fd 100 rt 120]") == LOGO_FINE);
    r = check_drawing(&any_way, &target, ran_turtle.segment, ran_turtle.segments, &ran_program);
    CHECK(r.verdict == CHECK_TOO_FEW_LINES && r.have == 3 && r.want == 4);
}

#define TRIANGLE "repeat 3 [fd 100 rt 120]"
static void test_a_triangle_three_ways_and_nearly(void) {
    task(TRIANGLE);
    CHECK(judged(&any_way, STYLE_CLASSIC, "rt 30 fd 100 rt 120 fd 100 rt 120 fd 100") == CHECK_RIGHT);
    CHECK(judged(&any_way, STYLE_CLASSIC, "lt 90 repeat 3 [fd 100 lt 120]") == CHECK_RIGHT);
    CHECK(judged(&any_way, STYLE_C, "repeat (3) { move_turtle(50); move_turtle(50); turn_right(120); }") == CHECK_RIGHT);
    CHECK(judged(&any_way, STYLE_CLASSIC, "repeat 3 [fd 100 rt 90]") == CHECK_OPEN);
    CHECK(judged(&any_way, STYLE_CLASSIC, "fd 100 rt 120 fd 100") == CHECK_OPEN);
    CHECK(judged(&any_way, STYLE_CLASSIC, "fd 100 rt 135 fd 141.42 rt 135 fd 100") == CHECK_WRONG_SHAPE); /* closed, three lines, not equal sides */
    CHECK(judged(&any_way, STYLE_CLASSIC, SQUARE) == CHECK_TOO_MANY_LINES);
}

#define HOUSE "repeat 4 [fd 100 rt 90] fd 100 rt 30 repeat 3 [fd 100 rt 120]"
static void test_a_house_three_ways_and_nearly(void) {
    task(HOUSE);
    CHECK(judged(&upright, STYLE_CLASSIC, "rt 90 repeat 4 [fd 100 lt 90] lt 90 fd 100 rt 90 lt 60 repeat 3 [fd 100 rt 120]") == CHECK_RIGHT);
    CHECK(judged(&upright, STYLE_CLASSIC, "rt 30 repeat 3 [fd 100 rt 120] rt 60 repeat 4 [fd 100 rt 90]") == CHECK_RIGHT); /* the roof first */
    CHECK(judged(&upright, STYLE_C, "void sq() { repeat (4) { move_turtle(100); turn_left(90); } } sq(); move_turtle(100); turn_left(30); "
                                    "repeat (3) { move_turtle(100); turn_left(120); }") == CHECK_RIGHT); /* a mirror image is the same house */
    CHECK(judged(&upright, STYLE_CLASSIC, "repeat 4 [fd 100 rt 90] fd 100 rt 30 fd 100 rt 120 fd 100") == CHECK_RIGHT); /* the roof's foot is the wall's top */
    CHECK(judged(&upright, STYLE_CLASSIC, SQUARE) == CHECK_TOO_FEW_LINES);
    CHECK(judged(&upright, STYLE_CLASSIC, "repeat 4 [fd 100 rt 90] fd 100 rt 30 fd 100") == CHECK_OPEN); /* half a roof */
    CHECK(judged(&upright, STYLE_CLASSIC, "rt 180 " HOUSE) != CHECK_RIGHT);                             /* upside down is no house */
    CHECK(judged(&upright, STYLE_CLASSIC, "repeat 4 [fd 100 rt 90] fd 100 rt 90 repeat 3 [fd 100 rt 120]") != CHECK_RIGHT); /* the roof hangs into the walls */
}

static const struct check_spec circle = {.measure = MEASURE_CIRCLE, .smallest = 20.0f, .largest = 40.0f};
static void test_a_circle_by_its_roundness(void) {
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 36 [fd 5 rt 10]") == CHECK_RIGHT);
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 180 [fd 1 lt 2]") == CHECK_RIGHT);
    CHECK(judged(&circle, STYLE_C, "for (int i = 0; i < 72; i++) { move_turtle(2.5); turn_right(5); }") == CHECK_RIGHT);
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 360 [fd 1 rt 1]") == CHECK_TOO_BIG);
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 36 [fd 1 rt 10]") == CHECK_TOO_SMALL);
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 30 [fd 5 rt 10]") == CHECK_OPEN);
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 8 [fd 22 rt 45]") == CHECK_NOT_ROUND);
    CHECK(judged(&circle, STYLE_CLASSIC, "repeat 4 [fd 50 rt 90]") == CHECK_NOT_ROUND);
    CHECK(judged(&circle, STYLE_CLASSIC, "pu fd 10") == CHECK_EMPTY);
}

static void test_what_the_program_must_be_made_with(void) {
    struct check_spec spec = any_way;
    task(SQUARE);
    spec.needs = NEED_LOOP;
    CHECK(judged(&spec, STYLE_CLASSIC, "fd 100 rt 90 fd 100 rt 90 fd 100 rt 90 fd 100") == CHECK_NEEDS_LOOP);
    CHECK(judged(&spec, STYLE_CLASSIC, SQUARE) == CHECK_RIGHT);
    CHECK(judged(&spec, STYLE_C, "int i = 0; while (i < 4) { move_turtle(100); turn_right(90); i++; }") == CHECK_RIGHT);
    spec.needs = NEED_OWN_WORD, spec.named = "square";
    CHECK(judged(&spec, STYLE_CLASSIC, SQUARE) == CHECK_NEEDS_OWN_WORD);
    CHECK(judged(&spec, STYLE_CLASSIC, "to square " SQUARE " end " SQUARE) == CHECK_NEEDS_OWN_WORD); /* taught, never used */
    CHECK(judged(&spec, STYLE_CLASSIC, "to box " SQUARE " end box") == CHECK_NEEDS_NAMED);
    CHECK(judged(&spec, STYLE_CLASSIC, "to SQUARE " SQUARE " end square") == CHECK_RIGHT);
    CHECK(judged(&spec, STYLE_C, "void square() { repeat (4) { move_turtle(100); turn_right(90); } } square();") == CHECK_RIGHT);
    spec.needs = NEED_OWN_WORD | NEED_INPUT, spec.named = NULL;
    CHECK(judged(&spec, STYLE_CLASSIC, "to box " SQUARE " end box") == CHECK_NEEDS_INPUT);
    CHECK(judged(&spec, STYLE_CLASSIC, "to box :s repeat 4 [fd :s rt 90] end box 100") == CHECK_RIGHT);
    spec.needs = NEED_RECURSION;
    CHECK(judged(&spec, STYLE_CLASSIC, "to box :s repeat 4 [fd :s rt 90] end box 100") == CHECK_NEEDS_RECURSION);
    CHECK(judged(&spec, STYLE_CLASSIC, "to side :n if :n = 0 [stop] fd 100 rt 90 side :n - 1 end side 4") == CHECK_RIGHT);
    spec.needs = NEED_VALUE;
    CHECK(judged(&spec, STYLE_CLASSIC, SQUARE) == CHECK_NEEDS_VALUE);
    CHECK(judged(&spec, STYLE_CLASSIC, "make \"s 100 repeat 4 [fd :s rt 90]") == CHECK_RIGHT);
    spec.needs = NEED_WHILE;
    CHECK(judged(&spec, STYLE_C, "repeat (4) { move_turtle(100); turn_right(90); }") == CHECK_NEEDS_WHILE);
}

static void test_colours(void) {
    struct check_spec spec = any_way;
    struct check_result r;
    task(SQUARE);
    spec.colours = 4;
    CHECK(judged(&spec, STYLE_CLASSIC, "repeat 4 [setpc repcount fd 100 rt 90]") == CHECK_RIGHT);
    CHECK(judged(&spec, STYLE_CLASSIC, "setpc \"red fd 100 rt 90 setpc \"blue fd 100 rt 90 setpc \"green fd 100 rt 90 setpc \"pink fd 100") == CHECK_RIGHT);
    CHECK(ran_classic("repeat 4 [setpc repcount / 2 fd 100 rt 90]") == LOGO_FINE);
    r = check_drawing(&spec, &target, ran_turtle.segment, ran_turtle.segments, &ran_program);
    CHECK(r.verdict == CHECK_NEEDS_COLOURS && r.have == 3 && r.want == 4);
    CHECK(check_colours(NULL, 0) == 0);
}

static void test_a_picture_of_ones_own(void) {
    const struct check_spec own = {.measure = MEASURE_LINES, .smallest = 6.0f, .own = true};
    task("repeat 6 [fd 50 rt 60]");
    CHECK(judged(&own, STYLE_CLASSIC, "repeat 6 [fd 50 rt 60]") == CHECK_NOT_YOUR_OWN);
    CHECK(judged(&own, STYLE_CLASSIC, "repeat 6 [fd 20 rt 60]") == CHECK_NOT_YOUR_OWN); /* only smaller: still the example */
    CHECK(judged(&own, STYLE_CLASSIC, "repeat 8 [fd 50 rt 45]") == CHECK_RIGHT);
    CHECK(judged(&own, STYLE_CLASSIC, "repeat 5 [fd 50 rt 72]") == CHECK_TOO_FEW_LINES);
}

static void test_too_much_to_judge_and_nothing_run(void) {
    uint32_t n = 0;
    task(SQUARE);
    for (uint32_t i = 0; i < FIGURE_LINES_MAX + 5u; i++) {
        kept[n++] = (struct turtle_segment){(float)i * 3.0f, 0, (float)i * 3.0f, 2.0f + (float)(i % 5u), 0, 1, MARK_LINE};
    }
    CHECK(check_drawing(&any_way, &target, kept, n, NULL).verdict == CHECK_TOO_MUCH);
    CHECK(ran_classic(SQUARE) == LOGO_FINE);
    CHECK(check_drawing(&(struct check_spec){.measure = MEASURE_FIGURE, .turn = true, .smallest = 0.9f, .largest = 1.1f, .needs = NEED_LOOP},
                        &target, ran_turtle.segment, ran_turtle.segments, NULL).verdict == CHECK_NEEDS_LOOP); /* no program: no need met */
}

int main(void) {
    RUN(test_a_square_three_ways);
    RUN(test_a_square_nearly);
    RUN(test_the_counts_come_with_the_verdict);
    RUN(test_a_triangle_three_ways_and_nearly);
    RUN(test_a_house_three_ways_and_nearly);
    RUN(test_a_circle_by_its_roundness);
    RUN(test_what_the_program_must_be_made_with);
    RUN(test_colours);
    RUN(test_a_picture_of_ones_own);
    RUN(test_too_much_to_judge_and_nothing_run);
    return check_failures != 0;
}
