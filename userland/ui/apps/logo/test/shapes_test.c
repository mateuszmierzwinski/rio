/* shapes: polygons, ellipses, lines and stars made of triangles, with no seams inside them. */
#include "shapes.h"

#include <string.h>

#include "check.h"

#define SIDE 80
#define INK 0xff204080u
static uint32_t px[SIDE * SIDE];
static struct canvas c = {px, SIDE, SIDE, SIDE};

static void clear(void) {
    memset(px, 0, sizeof px);
}

static uint32_t at(int x, int y) {
    return px[y * SIDE + x];
}

static uint32_t count(uint32_t colour) {
    uint32_t n = 0;
    for (int i = 0; i < SIDE * SIDE; i++) {
        n += px[i] == colour ? 1u : 0u;
    }
    return n;
}

static void test_a_polygon_is_filled_without_seams(void) {
    const struct shape_point square[4] = {{10, 10}, {70, 10}, {70, 70}, {10, 70}};
    clear();
    shape_polygon(&c, square, 4, INK);
    for (int y = 12; y < 68; y++) {
        for (int x = 12; x < 68; x++) {
            CHECK(at(x, y) == INK);
        }
    }
    CHECK(at(5, 5) == 0 && at(75, 40) == 0 && at(40, 75) == 0);
}

static void test_too_few_or_too_many_corners_draw_nothing(void) {
    struct shape_point many[SHAPES_CORNERS_MAX + 1u] = {{10, 10}, {70, 10}};
    clear();
    shape_polygon(&c, many, 2, INK);
    shape_polygon(&c, many, 0, INK);
    shape_polygon(&c, many, SHAPES_CORNERS_MAX + 1u, INK);
    CHECK(count(0) == SIDE * SIDE);
}

static void test_an_ellipse(void) {
    clear();
    shape_ellipse(&c, 40, 40, 30, 10, 0, INK);
    CHECK(at(40, 40) == INK && at(15, 40) == INK && at(65, 40) == INK && at(40, 33) == INK);
    CHECK(at(40, 25) == 0 && at(40, 55) == 0 && at(5, 40) == 0);
    clear();
    shape_ellipse(&c, 40, 40, 30, 10, 90, INK); /* turned a quarter: tall now */
    CHECK(at(40, 15) == INK && at(40, 65) == INK && at(15, 40) == 0 && at(65, 40) == 0);
    for (int y = 20; y < 60; y++) {
        CHECK(at(40, y) == INK && at(37, y) == INK && at(43, y) == INK); /* no seam through the middle */
    }
}

static void test_a_line_has_width_and_round_ends(void) {
    clear();
    shape_line(&c, 20, 40, 60, 40, 8, INK);
    CHECK(at(40, 40) == INK && at(40, 37) == INK && at(40, 43) == INK && at(40, 46) == 0 && at(40, 34) == 0);
    CHECK(at(18, 40) == INK && at(62, 40) == INK && at(10, 40) == 0); /* the ends are round, a little past the points */
    clear();
    shape_line(&c, 40, 40, 40, 40, 10, INK); /* no length: a dot */
    CHECK(at(40, 40) == INK && at(40, 47) == 0);
}

static void test_an_arc_and_a_star(void) {
    clear();
    shape_arc(&c, 40, 40, 20, 0, 180, 4, INK); /* the right half of a circle's rim */
    CHECK(at(60, 40) == INK && at(40, 20) == INK && at(40, 60) == INK && at(20, 40) == 0 && at(40, 40) == 0);
    clear();
    shape_star(&c, 40, 40, 30, INK);
    CHECK(at(40, 40) == INK && at(40, 14) == INK && at(40, 68) == 0 && at(12, 20) == 0); /* a point at the top, none at the foot */
    CHECK(shape_rgb(0x123456u) == 0xff123456u && shape_rgb(0xff123456u) == 0xff123456u);
}

static void test_outside_the_canvas_is_harmless(void) {
    const struct shape_point far[3] = {{-5000, -5000}, {9000, -100}, {40, 99999}};
    clear();
    shape_polygon(&c, far, 3, INK);
    shape_ellipse(&c, -200, -200, 50, 50, 0, INK);
    shape_line(&c, -1e6f, 40, 1e6f, 40, 4, INK);
    shape_star(&c, 1e5f, 1e5f, 10, INK);
    CHECK(at(40, 40) == INK); /* the long line crosses the canvas */
}

int main(void) {
    RUN(test_a_polygon_is_filled_without_seams);
    RUN(test_too_few_or_too_many_corners_draw_nothing);
    RUN(test_an_ellipse);
    RUN(test_a_line_has_width_and_round_ends);
    RUN(test_an_arc_and_a_star);
    RUN(test_outside_the_canvas_is_harmless);
    return check_failures != 0;
}
