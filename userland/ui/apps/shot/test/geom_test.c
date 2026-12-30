/* geom: drags, cuts, unions, fitting, and the window's places as the picture's. */
#include "geom.h"

#include <stdlib.h>

#include "check.h"

static bool is(struct canvas_rect r, int32_t x, int32_t y, int32_t w, int32_t h) {
    return r.x == x && r.y == y && r.w == w && r.h == h;
}

static void test_drags(void) {
    CHECK(is(geom_of_drag((struct geom_point){10, 20}, (struct geom_point){110, 70}), 10, 20, 100, 50));
    CHECK(is(geom_of_drag((struct geom_point){110, 70}, (struct geom_point){10, 20}), 10, 20, 100, 50));
    CHECK(is(geom_of_drag((struct geom_point){5, 5}, (struct geom_point){5, 5}), 5, 5, 0, 0)); /* went nowhere */
    CHECK(geom_of_drag((struct geom_point){5, 5}, (struct geom_point){90, 5}).h == 0);
}

static void test_cuts_are_clipped(void) {
    struct canvas_rect out = {9, 9, 9, 9};
    CHECK(geom_crop((struct canvas_rect){10, 10, 50, 40}, 100, 100, &out) && is(out, 10, 10, 50, 40));
    CHECK(geom_crop((struct canvas_rect){-10, -10, 50, 40}, 100, 100, &out) && is(out, 0, 0, 40, 30));
    CHECK(geom_crop((struct canvas_rect){80, 90, 50, 40}, 100, 100, &out) && is(out, 80, 90, 20, 10));
}

static void test_empty_cuts_are_refused(void) {
    struct canvas_rect out = {9, 9, 9, 9};
    CHECK(!geom_crop((struct canvas_rect){10, 10, 0, 40}, 100, 100, &out));
    CHECK(!geom_crop((struct canvas_rect){10, 10, 40, -3}, 100, 100, &out));
    CHECK(!geom_crop((struct canvas_rect){100, 10, 40, 40}, 100, 100, &out));
    CHECK(!geom_crop((struct canvas_rect){-40, 10, 40, 40}, 100, 100, &out));
    CHECK(!geom_crop((struct canvas_rect){0, 0, 10, 10}, 0, 0, &out) && is(out, 9, 9, 9, 9));
}

static void test_a_cut_is_a_picture(void) {
    uint32_t px[4 * 3];
    struct canvas from = {px, 3, 3, 4}, out = {NULL, 0, 0, 0}; /* rows a pixel longer than the picture */
    for (uint32_t i = 0; i < 12; i++) {
        px[i] = 0xff000000u | i;
    }
    CHECK(geom_cut(&from, (struct canvas_rect){1, 1, 5, 5}, &out));
    CHECK(out.width == 2 && out.height == 2 && out.stride == 2);
    CHECK(out.px[0] == px[5] && out.px[1] == px[6] && out.px[2] == px[9] && out.px[3] == px[10]);
    free(out.px);
    out.px = NULL;
    CHECK(!geom_cut(&from, (struct canvas_rect){1, 1, 0, 0}, &out) && !geom_cut(NULL, (struct canvas_rect){0, 0, 1, 1}, &out));
    from.px = NULL;
    CHECK(!geom_cut(&from, (struct canvas_rect){0, 0, 1, 1}, &out) && out.px == NULL);
}

static void test_unions(void) {
    struct canvas_rect a = {10, 10, 10, 10}, b = {30, 5, 10, 10}, none = {500, 500, 0, 9};
    CHECK(is(geom_union(a, b), 10, 5, 30, 15));
    CHECK(is(geom_union(a, none), 10, 10, 10, 10) && is(geom_union(none, b), 30, 5, 10, 10));
    CHECK(geom_union(none, none).w == 0);
}

static void test_fitting(void) {
    struct canvas_rect room = {10, 100, 800, 400};
    CHECK(is(geom_fit(room, 1600, 400), 10, 200, 800, 200));  /* too wide */
    CHECK(is(geom_fit(room, 400, 800), 310, 100, 200, 400));  /* too high */
    CHECK(is(geom_fit(room, 200, 100), 310, 250, 200, 100));  /* small: as it is, in the middle */
    CHECK(is(geom_fit(room, 8000, 1), 10, 299, 800, 1));      /* never thinner than a pixel */
    CHECK(geom_fit(room, 0, 100).w == 0 && geom_fit(room, 100, -1).w == 0);
    CHECK(geom_fit((struct canvas_rect){0, 0, 0, 400}, 100, 100).w == 0);
}

static void test_inside(void) {
    struct canvas_rect r = {10, 10, 5, 5};
    CHECK(geom_inside(r, 10, 10) && geom_inside(r, 14, 14));
    CHECK(!geom_inside(r, 15, 10) && !geom_inside(r, 9, 10) && !geom_inside((struct canvas_rect){0, 0, 0, 5}, 0, 0));
}

static void test_places_in_the_picture(void) {
    struct canvas_rect shown = {100, 50, 640, 360};
    struct geom_point at = {-1, -1};
    CHECK(geom_to_picture(shown, 1280, 720, 100, 50, &at) && at.x == 0 && at.y == 0);
    CHECK(geom_to_picture(shown, 1280, 720, 420, 230, &at) && at.x == 640 && at.y == 360);
    CHECK(geom_to_picture(shown, 1280, 720, 739, 409, &at) && at.x == 1278 && at.y == 718);
    CHECK(geom_to_picture(shown, 1280, 720, 5000, -5000, &at) && at.x == 1279 && at.y == 0); /* outside: the nearest inside */
    at = (struct geom_point){-1, -1};
    CHECK(!geom_to_picture((struct canvas_rect){0, 0, 0, 0}, 1280, 720, 5, 5, &at));
    CHECK(!geom_to_picture(shown, 0, 720, 5, 5, &at) && at.x == -1 && at.y == -1);
}

int main(void) {
    RUN(test_drags);
    RUN(test_cuts_are_clipped);
    RUN(test_empty_cuts_are_refused);
    RUN(test_a_cut_is_a_picture);
    RUN(test_unions);
    RUN(test_fitting);
    RUN(test_inside);
    RUN(test_places_in_the_picture);
    return check_failures != 0;
}
