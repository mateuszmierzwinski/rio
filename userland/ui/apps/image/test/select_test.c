/* select: each shape's pixels counted by hand, the three ways of combining,
 * inverting, the bounds, the magic wand's tolerance and its edges, and
 * shapes that lie partly or wholly outside the document. */
#include "select.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

static size_t selected(const struct selection *s) {
    size_t count = 0;
    for (int32_t y = 0; y < s->height; y++) {
        for (int32_t x = 0; x < s->width; x++) {
            count += select_holds(s, x, y) ? 1u : 0u;
        }
    }
    return count;
}

static struct draw_point at(int32_t x, int32_t y) {
    return (struct draw_point){x, y};
}

static void test_nothing_selected_covers_everything(void) {
    struct selection s;
    CHECK(!select_begin(&s, 0, 4) && s.mask == NULL && !select_begin(&s, 4, -1));
    CHECK(select_begin(&s, 8, 6) && !s.any && selected(&s) == 0);
    CHECK(select_covers(&s, 0, 0) && select_covers(&s, 7, 5) && !select_holds(&s, 3, 3));
    CHECK(!select_covers(&s, 8, 0) && !select_covers(&s, 0, 6) && !select_covers(&s, -1, 0) && !select_holds(&s, -1, -1));
    CHECK(select_bounds(&s).w == 0 && select_area(&s).w == 8 && select_area(&s).h == 6);
    select_end(&s);
    CHECK(s.mask == NULL && s.width == 0);
}

static void test_rectangle(void) {
    struct selection s;
    struct canvas_rect b;
    CHECK(select_begin(&s, 8, 6) && select_rect(&s, at(1, 1), at(3, 2), SELECT_REPLACE));
    b = select_bounds(&s);
    CHECK(s.any && selected(&s) == 6 && b.x == 1 && b.y == 1 && b.w == 3 && b.h == 2);
    CHECK(select_holds(&s, 1, 1) && select_holds(&s, 3, 2) && !select_holds(&s, 4, 2) && !select_holds(&s, 0, 1));
    CHECK(select_covers(&s, 2, 2) && !select_covers(&s, 5, 5)); /* with a selection, only what it holds */
    CHECK(select_rect(&s, at(3, 2), at(1, 1), SELECT_REPLACE) && selected(&s) == 6); /* corners in any order */
    CHECK(select_rect(&s, at(5, 5), at(5, 5), SELECT_REPLACE) && selected(&s) == 1 && select_holds(&s, 5, 5));
    CHECK(select_rect(&s, at(-5, -5), at(1, 0), SELECT_REPLACE) && selected(&s) == 2); /* clipped */
    CHECK(select_rect(&s, at(INT32_MIN, INT32_MIN), at(INT32_MAX, INT32_MAX), SELECT_REPLACE) && selected(&s) == 48);
    CHECK(select_rect(&s, at(20, 20), at(30, 30), SELECT_REPLACE) && !s.any); /* wholly outside: nothing */
    select_end(&s);
}

static void test_combining(void) {
    struct selection s;
    struct canvas_rect b;
    CHECK(select_begin(&s, 8, 6) && select_rect(&s, at(0, 0), at(1, 1), SELECT_REPLACE));
    CHECK(select_rect(&s, at(1, 1), at(2, 2), SELECT_ADD) && selected(&s) == 7); /* 4 + 4 - 1 shared */
    b = select_bounds(&s);
    CHECK(b.x == 0 && b.y == 0 && b.w == 3 && b.h == 3);
    CHECK(select_rect(&s, at(0, 0), at(0, 5), SELECT_SUBTRACT) && selected(&s) == 5 && !select_holds(&s, 0, 0));
    CHECK(select_rect(&s, at(0, 0), at(7, 5), SELECT_SUBTRACT) && !s.any && selected(&s) == 0);
    CHECK(select_rect(&s, at(2, 2), at(3, 3), SELECT_SUBTRACT) && !s.any); /* from nothing: still nothing */
    CHECK(select_rect(&s, at(2, 2), at(3, 3), SELECT_ADD) && selected(&s) == 4);
    select_end(&s);
}

static void test_all_none_invert(void) {
    struct selection s;
    CHECK(select_begin(&s, 8, 6));
    select_invert(&s); /* nothing selected: everything */
    CHECK(s.any && selected(&s) == 48);
    select_invert(&s);
    CHECK(!s.any && selected(&s) == 0);
    CHECK(select_rect(&s, at(1, 1), at(3, 2), SELECT_REPLACE));
    select_invert(&s);
    CHECK(selected(&s) == 42 && !select_holds(&s, 2, 2) && select_holds(&s, 0, 0));
    select_all(&s);
    CHECK(s.any && selected(&s) == 48 && select_bounds(&s).w == 8 && select_bounds(&s).h == 6);
    select_none(&s);
    CHECK(!s.any && selected(&s) == 0);
    select_end(&s);
}

static void test_ellipse(void) {
    struct selection s;
    CHECK(select_begin(&s, 9, 9) && select_ellipse(&s, at(0, 0), at(4, 4), SELECT_REPLACE));
    /* A 5 x 5 box: rows of 3, 5, 5, 5, 3 pixels whose centres are inside. */
    CHECK(selected(&s) == 21 && !select_holds(&s, 0, 0) && !select_holds(&s, 4, 4) && select_holds(&s, 1, 0));
    CHECK(select_holds(&s, 0, 1) && select_holds(&s, 2, 2) && select_bounds(&s).w == 5 && select_bounds(&s).h == 5);
    CHECK(select_ellipse(&s, at(4, 4), at(0, 0), SELECT_REPLACE) && selected(&s) == 21);
    CHECK(select_ellipse(&s, at(7, 7), at(7, 7), SELECT_REPLACE) && selected(&s) == 1 && select_holds(&s, 7, 7));
    CHECK(select_ellipse(&s, at(2, 3), at(6, 3), SELECT_REPLACE) && selected(&s) == 5); /* one row high: all of it */
    CHECK(select_ellipse(&s, at(-100, -100), at(100, 100), SELECT_REPLACE) && selected(&s) == 81);
    CHECK(select_ellipse(&s, at(INT32_MIN, INT32_MIN), at(INT32_MAX, INT32_MAX), SELECT_REPLACE) && selected(&s) == 81);
    CHECK(select_ellipse(&s, at(0, 0), at(4, 4), SELECT_SUBTRACT) && selected(&s) == 60);
    select_end(&s);
}

static void test_polygon(void) {
    static const struct draw_point triangle[] = {{0, 0}, {8, 0}, {0, 8}};
    static const struct draw_point far[] = {{INT32_MIN, INT32_MIN}, {INT32_MAX, INT32_MIN}, {INT32_MAX, INT32_MAX}, {INT32_MIN, INT32_MAX}};
    static const struct draw_point outside[] = {{20, 20}, {30, 20}, {20, 30}};
    struct selection s;
    CHECK(select_begin(&s, 10, 10) && select_polygon(&s, triangle, 3, SELECT_REPLACE));
    /* Pixel centres with x + y + 1 < 8: rows of 7, 6, ... 1. */
    CHECK(selected(&s) == 28 && select_holds(&s, 0, 0) && select_holds(&s, 6, 0) && !select_holds(&s, 7, 0));
    CHECK(select_holds(&s, 0, 6) && !select_holds(&s, 0, 7) && !select_holds(&s, 4, 4) && select_holds(&s, 3, 3));
    CHECK(select_polygon(&s, triangle, 2, SELECT_REPLACE) && !s.any); /* two corners hold nothing */
    CHECK(select_polygon(&s, triangle, 0, SELECT_ADD) && !s.any);
    CHECK(select_polygon(&s, outside, 3, SELECT_REPLACE) && !s.any);
    CHECK(select_polygon(&s, far, 4, SELECT_REPLACE) && selected(&s) == 100);
    CHECK(select_polygon(&s, triangle, 3, SELECT_SUBTRACT) && selected(&s) == 72);
    select_end(&s);
}

static void test_polygon_of_many_corners(void) {
    struct draw_point *zigzag = malloc((SELECT_POINTS_MAX + 100u) * sizeof *zigzag);
    struct selection s;
    for (size_t i = 0; i < SELECT_POINTS_MAX + 100u; i++) {
        zigzag[i] = at((int32_t)(i % 7u), (int32_t)(i % 5u));
    }
    CHECK(select_begin(&s, 10, 10) && select_polygon(&s, zigzag, SELECT_POINTS_MAX + 100u, SELECT_REPLACE));
    CHECK(select_bounds(&s).w <= 7 && select_bounds(&s).h <= 5); /* never outside its corners */
    select_end(&s);
    free(zigzag);
}

static void test_distance(void) {
    CHECK(select_distance(0xff000000u, 0xff000005u) == 5u && select_distance(0xff000005u, 0xff000000u) == 5u);
    CHECK(select_distance(0xff102030u, 0xff102030u) == 0u && select_distance(0xff000000u, 0xffffffffu) == 255u);
    CHECK(select_distance(0xff808080u, 0x80808080u) == 127u); /* alpha counts */
    CHECK(select_distance(0x00ff0000u, 0x000000ffu) == 0u);   /* two see-through pixels are alike */
    CHECK(select_distance(0x00ff0000u, 0x01ff0000u) == 1u);
}

static void test_wand(void) {
    /* A row of greys 0, 10, 20, 30, 100 over a row of 0, 0, 100, 0, 0. */
    static const uint32_t px[10] = {0xff000000u, 0xff0a0a0au, 0xff141414u, 0xff1e1e1eu, 0xff646464u,
                                    0xff000000u, 0xff000000u, 0xff646464u, 0xff000000u, 0xff000000u};
    struct selection s;
    uint8_t out[10] = {0};
    CHECK(select_begin(&s, 5, 2) && select_wand(&s, px, at(0, 0), 0, SELECT_REPLACE));
    CHECK(selected(&s) == 3 && select_holds(&s, 0, 0) && select_holds(&s, 0, 1) && select_holds(&s, 1, 1));
    CHECK(select_wand(&s, px, at(0, 0), 20, SELECT_REPLACE) && selected(&s) == 5); /* 0, 10 and 20 are within 20 of 0 */
    CHECK(select_holds(&s, 2, 0) && !select_holds(&s, 3, 0) && !select_holds(&s, 3, 1)); /* (3,1) is like it but cut off */
    CHECK(select_wand(&s, px, at(0, 0), 30, SELECT_REPLACE) && selected(&s) == 8);  /* through (3,0) to the far side */
    CHECK(select_wand(&s, px, at(0, 0), 255, SELECT_REPLACE) && selected(&s) == 10);
    CHECK(select_wand(&s, px, at(4, 0), 0, SELECT_REPLACE) && selected(&s) == 1);   /* (2,1) is alike but only cornerwise */
    CHECK(select_wand(&s, px, at(0, 0), 0, SELECT_ADD) && selected(&s) == 4);
    CHECK(select_wand(&s, px, at(1, 1), 0, SELECT_SUBTRACT) && selected(&s) == 1);
    CHECK(select_wand(&s, px, at(5, 0), 0, SELECT_REPLACE) && !s.any); /* outside: nothing */
    CHECK(select_flood(px, 5, 2, at(-1, 0), 255, out) == 0 && select_flood(px, 5, 2, at(0, 2), 255, out) == 0);
    CHECK(select_flood(px, 0, 0, at(0, 0), 255, out) == 0 && out[0] == 0);
    CHECK(select_flood(px, 5, 2, at(4, 1), 0, out) == 2 && out[9] == 255 && out[8] == 255 && out[7] == 0);
    select_end(&s);
}

static void test_shift(void) {
    struct selection s;
    struct canvas_rect b;
    CHECK(select_begin(&s, 8, 6) && select_rect(&s, at(1, 1), at(3, 2), SELECT_REPLACE) && select_shift(&s, 2, 3));
    b = select_bounds(&s);
    CHECK(selected(&s) == 6 && b.x == 3 && b.y == 4 && b.w == 3 && b.h == 2);
    CHECK(select_shift(&s, 4, 0) && selected(&s) == 2 && select_bounds(&s).x == 7); /* what leaves is lost */
    CHECK(select_shift(&s, -7, -4) && select_holds(&s, 0, 0) && select_holds(&s, 0, 1) && selected(&s) == 2);
    CHECK(select_shift(&s, INT32_MAX, INT32_MIN) && !s.any);
    select_all(&s);
    CHECK(select_shift(&s, INT32_MIN, INT32_MAX) && !s.any);
    select_end(&s);
}

static void test_copy(void) {
    struct selection s, copy;
    CHECK(select_begin(&s, 8, 6) && select_rect(&s, at(1, 1), at(3, 2), SELECT_REPLACE) && select_copy(&copy, &s));
    CHECK(copy.mask != s.mask && copy.any && copy.width == 8 && copy.height == 6 && selected(&copy) == 6);
    select_none(&s);
    CHECK(selected(&copy) == 6);
    select_end(&s), select_end(&copy);
}

int main(void) {
    RUN(test_nothing_selected_covers_everything);
    RUN(test_rectangle);
    RUN(test_combining);
    RUN(test_all_none_invert);
    RUN(test_ellipse);
    RUN(test_polygon);
    RUN(test_polygon_of_many_corners);
    RUN(test_distance);
    RUN(test_wand);
    RUN(test_shift);
    RUN(test_copy);
    return check_failures != 0;
}
