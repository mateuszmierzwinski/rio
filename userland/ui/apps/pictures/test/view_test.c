/* view: a picture's place at a zoom and a pan, the zoom's steps, a folder's pictures in order, the steps through them. */
#include "view.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static const struct canvas_rect space = {10, 48, 800, 600};

static bool is_rect(struct canvas_rect r, int32_t x, int32_t y, int32_t w, int32_t h) {
    return r.x == x && r.y == y && r.w == w && r.h == h;
}

static void test_a_large_picture_is_fitted(void) {
    struct view wide = view_of(1600, 600), tall = view_of(600, 2400);
    CHECK(is_rect(view_drawn(&wide, space), 10, 48 + 150, 800, 300));
    CHECK(view_scale(&wide, space) == 500 && view_percent(500) == 50);
    CHECK(is_rect(view_drawn(&tall, space), 10 + 325, 48, 150, 600));
    CHECK(view_scale(&tall, space) == 250);
}

static void test_a_small_picture_is_not_enlarged(void) {
    struct view small = view_of(100, 50), dot = view_of(1, 1);
    CHECK(is_rect(view_drawn(&small, space), 10 + 350, 48 + 275, 100, 50));
    CHECK(view_scale(&small, space) == 1000);
    CHECK(is_rect(view_drawn(&dot, space), 10 + 399, 48 + 299, 1, 1));
    CHECK(view_zoom_by(&dot, space, 1) && dot.zoom == 1250);
    CHECK(is_rect(view_drawn(&dot, space), 10 + 399, 48 + 299, 1, 1)); /* 1.25 pixels are one */
    view_zoom_to(&dot, space, VIEW_ZOOM_MAX);
    CHECK(is_rect(view_drawn(&dot, space), 10 + 396, 48 + 296, 8, 8) && dot.pan_x == 0 && dot.pan_y == 0);
}

static void test_a_very_wide_picture(void) {
    struct view wide = view_of(20000, 100), line = view_of(20000, 1);
    struct canvas_rect r = view_drawn(&wide, space);
    CHECK(is_rect(r, 10, 48 + 298, 800, 4));
    CHECK(view_scale(&wide, space) == 40 && view_percent(40) == 4);
    CHECK(is_rect(view_drawn(&line, space), 10, 48 + 299, 800, 1)); /* never thinner than a pixel */
    CHECK(!view_zoom_by(&wide, space, -1) && wide.zoom == VIEW_ZOOM_FIT); /* out from 4% is not 25% */
    CHECK(view_zoom_by(&wide, space, 1) && wide.zoom == 250);
    view_zoom_to(&wide, space, VIEW_ZOOM_MAX);
    r = view_drawn(&wide, space);
    CHECK(r.w == 160000 && r.h == 800 && wide.pan_x == 80000 - 400); /* its middle stayed in the middle */
    CHECK(view_pan_by(&wide, space, -2000000000, 0) && wide.pan_x == 160000 - 800);
    CHECK(view_drawn(&wide, space).x == 10 - (160000 - 800));
}

static void test_sizes_that_are_no_picture(void) {
    struct view none = view_of(0, 0), huge = view_of(VIEW_SIDE_MAX + 1, 10), largest = view_of(VIEW_SIDE_MAX, VIEW_SIDE_MAX);
    struct view minus = view_of(-5, 10), some = view_of(100, 100);
    const struct canvas_rect no_space = {0, 0, 0, -3};
    CHECK(view_drawn(&none, space).w == 0 && view_scale(&none, space) == 0);
    CHECK(view_drawn(&huge, space).w == 0 && view_drawn(&minus, space).h == 0);
    CHECK(!view_zoom_by(&none, space, 1) && !view_pan_by(&none, space, 5, 5));
    CHECK(view_drawn(&some, no_space).w == 0 && view_scale(&some, no_space) == 0);
    view_zoom_to(&some, no_space, 2000);
    CHECK(some.zoom == 2000 && some.pan_x == 0);
    view_zoom_to(&largest, space, VIEW_ZOOM_MAX);
    CHECK(view_drawn(&largest, space).w == 8 * VIEW_SIDE_MAX); /* 2^23: the limit's arithmetic holds */
    CHECK(largest.pan_x == 4 * VIEW_SIDE_MAX - 400 && largest.pan_y == 4 * VIEW_SIDE_MAX - 300);
    CHECK(view_percent(0) == 1 && view_percent(1000) == 100 && view_percent(333) == 33 && view_percent(667) == 67);
}

static void test_the_zoom_steps(void) {
    struct view v = view_of(400, 300);
    CHECK(view_zoom_step(1000, 1) == 1250 && view_zoom_step(1000, -1) == 750);
    CHECK(view_zoom_step(266, 1) == 333 && view_zoom_step(266, -1) == 250);
    CHECK(view_zoom_step(VIEW_ZOOM_MAX, 1) == VIEW_ZOOM_MAX && view_zoom_step(VIEW_ZOOM_MIN, -1) == VIEW_ZOOM_MIN);
    CHECK(view_zoom_step(90000, 1) == VIEW_ZOOM_MAX && view_zoom_step(3, -1) == VIEW_ZOOM_MIN);
    view_zoom_to(&v, space, 5);
    CHECK(v.zoom == VIEW_ZOOM_MIN && is_rect(view_drawn(&v, space), 10 + 350, 48 + 262, 100, 75));
    CHECK(!view_zoom_by(&v, space, -1));
    view_zoom_to(&v, space, 900000);
    CHECK(v.zoom == VIEW_ZOOM_MAX && !view_zoom_by(&v, space, 1));
    CHECK(view_zoom_by(&v, space, -1) && v.zoom == 6000);
    view_zoom_to(&v, space, VIEW_ZOOM_FIT);
    CHECK(v.zoom == VIEW_ZOOM_FIT && v.pan_x == 0 && v.pan_y == 0 && view_scale(&v, space) == 1000);
}

static void test_the_pan_stops_at_the_edges(void) {
    struct view v = view_of(1600, 1200);
    view_zoom_to(&v, space, VIEW_ZOOM_ACTUAL);
    CHECK(v.pan_x == 400 && v.pan_y == 300); /* the middle of the picture in the middle of the space */
    CHECK(view_pan_by(&v, space, 100, -50) && v.pan_x == 300 && v.pan_y == 350);
    CHECK(is_rect(view_drawn(&v, space), 10 - 300, 48 - 350, 1600, 1200));
    CHECK(view_pan_by(&v, space, 5000, 5000) && v.pan_x == 0 && v.pan_y == 0);
    CHECK(!view_pan_by(&v, space, 1, 1)); /* at its left and top edge: no further */
    CHECK(view_pan_by(&v, space, -5000, -5000) && v.pan_x == 800 && v.pan_y == 600);
    CHECK(!view_pan_by(&v, space, -1, -1));
    view_zoom_to(&v, space, 500); /* now it fits: nothing to pan */
    CHECK(v.pan_x == 0 && v.pan_y == 0 && !view_pan_by(&v, space, -10, -10));
}

static void test_the_pan_one_way_and_after_a_resize(void) {
    struct view v = view_of(1600, 300);
    const struct canvas_rect larger = {0, 0, 1500, 900};
    view_zoom_to(&v, space, VIEW_ZOOM_ACTUAL);
    CHECK(view_pan_by(&v, space, -5000, -40) && v.pan_x == 800 && v.pan_y == 0); /* it fits down: it only moves across */
    CHECK(is_rect(view_drawn(&v, space), 10 - 800, 48 + 150, 1600, 300));
    view_clamp(&v, larger);
    CHECK(v.pan_x == 100 && is_rect(view_drawn(&v, larger), -100, 300, 1600, 300));
    v.pan_x = 999999, v.pan_y = -7; /* whatever it holds, what is drawn stays within the edges */
    CHECK(view_drawn(&v, larger).x == -100 && view_drawn(&v, larger).y == 300);
}

static void test_zooming_keeps_the_middle(void) {
    struct view v = view_of(1600, 1200);
    view_zoom_to(&v, space, VIEW_ZOOM_ACTUAL);
    (void)view_pan_by(&v, space, 200, 100); /* the picture's (600, 500) is in the middle */
    CHECK(v.pan_x == 200 && v.pan_y == 200);
    view_zoom_to(&v, space, 2000);
    CHECK(v.pan_x == 1200 - 400 && v.pan_y == 1000 - 300);
    view_zoom_to(&v, space, VIEW_ZOOM_ACTUAL);
    CHECK(v.pan_x == 200 && v.pan_y == 200);
}

static void test_the_status(void) {
    struct view v = view_of(1920, 1080), none = view_of(0, 0);
    char text[VIEW_STATUS];
    view_status(&v, space, 2, 12, text);
    CHECK(strcmp(text, "1920 \xc3\x97 1080   42%   3 of 12") == 0);
    view_status(&v, space, 40, 12, text); /* a place past the end is the end */
    CHECK(strstr(text, "12 of 12") != NULL);
    view_status(&none, space, 0, 3, text);
    CHECK(strcmp(text, "1 of 3") == 0);
    view_status(&none, space, 0, 0, text);
    CHECK(text[0] == '\0');
    v = view_of(VIEW_SIDE_MAX, VIEW_SIDE_MAX);
    view_zoom_to(&v, space, VIEW_ZOOM_MAX);
    view_status(&v, space, 4095, 4096, text);
    CHECK(strcmp(text, "1048576 \xc3\x97 1048576   800%   4096 of 4096") == 0); /* the longest there is fits */
}

static void test_which_names_are_pictures(void) {
    CHECK(view_is_picture("a.png") && view_is_picture("b.JPG") && view_is_picture("c.Jpeg") && view_is_picture("d.tar.png"));
    CHECK(!view_is_picture("a.gif") && !view_is_picture("a.bmp") && !view_is_picture("a.tga") && !view_is_picture("a.txt"));
    CHECK(!view_is_picture(".png") && !view_is_picture("png") && !view_is_picture("") && !view_is_picture(NULL));
    CHECK(!view_is_picture("a.png.bak") && !view_is_picture("apng"));
}

static void test_a_folders_list(void) {
    char names[8][VIEW_NAME];
    struct view_list l = {.name = names, .room = 8};
    static const char *const folder[] = {"zebra.png", "notes.txt", "Apple.jpg", "apple.jpg", "b10.png", ".", "..", "b2.JPEG"};
    uint32_t added = 0;
    for (size_t i = 0; i < sizeof folder / sizeof folder[0]; i++) {
        added += view_list_add(&l, folder[i]) ? 1u : 0u;
    }
    CHECK(added == 5 && l.count == 5);
    view_list_settle(&l, "b10.png");
    CHECK(strcmp(l.name[0], "Apple.jpg") == 0 && strcmp(l.name[1], "apple.jpg") == 0 && strcmp(l.name[2], "b10.png") == 0);
    CHECK(strcmp(l.name[3], "b2.JPEG") == 0 && strcmp(l.name[4], "zebra.png") == 0 && l.at == 2);
}

static void test_lists_at_their_limits(void) {
    char names[2][VIEW_NAME], long_name[VIEW_NAME + 8];
    struct view_list l = {.name = names, .room = 2}, none = {.name = names, .room = 0};
    memset(long_name, 'a', sizeof long_name);
    memcpy(long_name + VIEW_NAME, ".png", 5);
    CHECK(!view_list_add(&l, long_name) && l.count == 0); /* a name longer than a name's room */
    CHECK(view_list_add(&l, "a.png") && view_list_add(&l, "b.png") && !view_list_add(&l, "c.png")); /* full */
    view_list_settle(&l, "photo"); /* not in its own folder's list: it is the list */
    CHECK(l.count == 1 && l.at == 0 && strcmp(l.name[0], "photo") == 0);
    l.count = 0;
    view_list_settle(&l, "gone.png"); /* an empty folder, or one that could not be read */
    CHECK(l.count == 1 && l.at == 0 && strcmp(l.name[0], "gone.png") == 0);
    l.count = 0;
    view_list_settle(&l, "");
    CHECK(l.count == 0 && l.at == 0);
    view_list_settle(&l, long_name);
    CHECK(l.count == 0);
    view_list_settle(&none, "a.png");
    CHECK(none.count == 0 && none.at == 0);
}

static void test_the_steps_and_their_ends(void) {
    CHECK(view_step(2, 12, VIEW_NEXT) == 3 && view_step(2, 12, VIEW_PREVIOUS) == 1);
    CHECK(view_step(11, 12, VIEW_NEXT) == 11 && view_step(0, 12, VIEW_PREVIOUS) == 0); /* no going round */
    CHECK(view_step(5, 12, VIEW_FIRST) == 0 && view_step(5, 12, VIEW_LAST) == 11);
    CHECK(view_step(0, 1, VIEW_NEXT) == 0 && view_step(0, 1, VIEW_LAST) == 0);
    CHECK(view_step(0, 0, VIEW_NEXT) == 0 && view_step(0, 0, VIEW_PREVIOUS) == 0 && view_step(0, 0, VIEW_LAST) == 0);
    CHECK(view_step(40, 12, VIEW_NEXT) == 11 && view_step(40, 12, VIEW_PREVIOUS) == 11); /* a place past the end */
    CHECK(view_step(3, 12, (enum view_move)99) == 3);
}

static void test_a_path_split(void) {
    char dir[32], tiny[4];
    const char *name = NULL;
    CHECK(view_split_path("/root/Pictures/a.png", dir, sizeof dir, &name) && strcmp(dir, "/root/Pictures") == 0 &&
          strcmp(name, "a.png") == 0);
    CHECK(view_split_path("a.png", dir, sizeof dir, &name) && strcmp(dir, ".") == 0 && strcmp(name, "a.png") == 0);
    CHECK(view_split_path("/a.png", dir, sizeof dir, &name) && strcmp(dir, "/") == 0 && strcmp(name, "a.png") == 0);
    CHECK(view_split_path("x/../a.png", dir, sizeof dir, &name) && strcmp(dir, "x/..") == 0);
    CHECK(!view_split_path("/root/Pictures/", dir, sizeof dir, &name) && !view_split_path("", dir, sizeof dir, &name));
    CHECK(!view_split_path("/root/a.png", tiny, sizeof tiny, &name) && !view_split_path("a.png", dir, 0, &name));
    CHECK(view_split_path("abc/d", tiny, sizeof tiny, &name) && strcmp(tiny, "abc") == 0);
}

int main(void) {
    test_a_large_picture_is_fitted();
    test_a_small_picture_is_not_enlarged();
    test_a_very_wide_picture();
    test_sizes_that_are_no_picture();
    test_the_zoom_steps();
    test_the_pan_stops_at_the_edges();
    test_the_pan_one_way_and_after_a_resize();
    test_zooming_keeps_the_middle();
    test_the_status();
    test_which_names_are_pictures();
    test_a_folders_list();
    test_lists_at_their_limits();
    test_the_steps_and_their_ends();
    test_a_path_split();
    return failures == 0 ? 0 : 1;
}
