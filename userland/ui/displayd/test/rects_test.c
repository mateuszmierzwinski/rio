#include "rects.h"

#include "check.h"

static bool same(struct canvas_rect a, struct canvas_rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static void test_intersections(void) {
    CHECK(same(rect_intersect((struct canvas_rect){0, 0, 10, 10}, (struct canvas_rect){5, 5, 10, 10}),
               (struct canvas_rect){5, 5, 5, 5}));
    CHECK(rect_empty(rect_intersect((struct canvas_rect){0, 0, 10, 10}, (struct canvas_rect){10, 0, 5, 5})));
    CHECK(rect_empty(rect_intersect((struct canvas_rect){0, 0, -10, 10}, (struct canvas_rect){0, 0, 5, 5})));
    CHECK(rect_overlaps((struct canvas_rect){0, 0, 2, 2}, (struct canvas_rect){1, 1, 2, 2}));
    CHECK(!rect_overlaps((struct canvas_rect){0, 0, 2, 2}, (struct canvas_rect){2, 0, 2, 2}));
}

static void test_unions_and_growth(void) {
    CHECK(same(rect_union((struct canvas_rect){0, 0, 2, 2}, (struct canvas_rect){5, 5, 1, 1}),
               (struct canvas_rect){0, 0, 6, 6}));
    CHECK(same(rect_union((struct canvas_rect){0, 0, 0, 0}, (struct canvas_rect){5, 5, 1, 1}),
               (struct canvas_rect){5, 5, 1, 1}));
    CHECK(same(rect_union((struct canvas_rect){3, 3, 1, 1}, (struct canvas_rect){0, 0, -1, 4}),
               (struct canvas_rect){3, 3, 1, 1}));
    CHECK(same(rect_grow((struct canvas_rect){10, 10, 4, 4}, 3), (struct canvas_rect){7, 7, 10, 10}));
}

static void test_subtraction(void) {
    struct canvas_rect out[4];
    CHECK(rect_subtract((struct canvas_rect){0, 0, 10, 10}, (struct canvas_rect){3, 3, 4, 4}, out) == 4);
    CHECK(same(out[0], (struct canvas_rect){0, 0, 10, 3}) && same(out[1], (struct canvas_rect){0, 7, 10, 3}));
    CHECK(same(out[2], (struct canvas_rect){0, 3, 3, 4}) && same(out[3], (struct canvas_rect){7, 3, 3, 4}));
    CHECK(rect_subtract((struct canvas_rect){0, 0, 10, 10}, (struct canvas_rect){-5, -5, 30, 30}, out) == 0);
    CHECK(rect_subtract((struct canvas_rect){0, 0, 10, 10}, (struct canvas_rect){20, 20, 3, 3}, out) == 1 &&
          same(out[0], (struct canvas_rect){0, 0, 10, 10}));
    CHECK(rect_subtract((struct canvas_rect){0, 0, 10, 10}, (struct canvas_rect){0, 5, 10, 10}, out) == 1 &&
          same(out[0], (struct canvas_rect){0, 0, 10, 5}));
}

int main(void) {
    RUN(test_intersections);
    RUN(test_unions_and_growth);
    RUN(test_subtraction);
    return check_failures != 0;
}
