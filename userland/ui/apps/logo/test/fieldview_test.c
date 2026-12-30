/* fieldview: the turtle's lines as pixels, added once each; the turtle over a copy of them. */
#include "fieldview.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define W 200
#define H 100
#define WHITE 0xffffffffu

static struct fieldview v;
static struct turtle t;
static struct turtle_segment segment[64];

static uint32_t at(int x, int y) {
    return canvas_get(&v.picture, x, y);
}

static void begin(void) {
    fieldview_end(&v);
    CHECK(fieldview_begin(&v, W, H));
    turtle_begin(&t, segment, 64);
}

static void test_a_white_field(void) {
    begin();
    CHECK(at(0, 0) == WHITE && at(W - 1, H - 1) == WHITE && v.drawn == 0);
    CHECK(!fieldview_begin(&(struct fieldview){0}, 0, 10) && !fieldview_begin(&(struct fieldview){0}, 10, -1));
}

static void test_the_middle_is_the_turtles_home(void) {
    int32_t x, y;
    begin();
    fieldview_pixel(&v, 0, 0, &x, &y);
    CHECK(x == 100 && y == 50);
    fieldview_pixel(&v, 30, 20, &x, &y);
    CHECK(x == 130 && y == 30); /* up in the turtle's world is up on the screen */
    fieldview_pixel(&v, 1e300, -1e300, &x, &y);
    CHECK(x <= 1000001 && y <= 1000001); /* no number breaks it */
}

static void test_lines_are_added_once(void) {
    struct canvas_rect changed;
    begin();
    t.colour = 0xff0000u;
    (void)turtle_forward(&t, 30);
    changed = fieldview_catch_up(&v, &t, t.segments);
    CHECK(v.drawn == 1 && at(100, 35) == 0xffff0000u && at(100, 10) == WHITE && at(120, 35) == WHITE);
    CHECK(changed.w > 0 && changed.w < 20 && changed.h >= 30 && changed.x <= 100 && changed.y <= 20);
    changed = fieldview_catch_up(&v, &t, t.segments);
    CHECK(changed.w == 0 && v.drawn == 1); /* nothing new: nothing touched */
    turtle_turn(&t, 90), (void)turtle_forward(&t, 40), (void)turtle_forward(&t, 10);
    changed = fieldview_catch_up(&v, &t, 2);
    CHECK(v.drawn == 2 && at(130, 20) == 0xffff0000u && at(145, 20) == WHITE); /* only up to the segment asked */
}

static void test_a_wipe_starts_again(void) {
    struct canvas_rect changed;
    begin();
    (void)turtle_forward(&t, 30);
    (void)fieldview_catch_up(&v, &t, t.segments);
    turtle_clean(&t);
    changed = fieldview_catch_up(&v, &t, t.segments);
    CHECK(changed.w == W && changed.h == H && at(100, 35) == WHITE && v.drawn == 0);
}

static void test_the_grid(void) {
    begin();
    (void)turtle_forward(&t, 30);
    fieldview_set_grid(&v, true, &t);
    CHECK(at(50, 10) != WHITE && at(10, 50) != WHITE && at(60, 10) == WHITE); /* lines every 50 steps from the middle */
    CHECK(at(100, 35) == 0xff1c1c1cu);                                        /* what was drawn is still there */
    fieldview_set_grid(&v, false, &t);
    CHECK(at(50, 10) == WHITE && at(100, 35) == 0xff1c1c1cu);
}

static void test_colour_poured(void) {
    begin();
    for (int i = 0; i < 4; i++) {
        (void)turtle_forward(&t, 20);
        turtle_turn(&t, 90);
    }
    t.pen_down = false, (void)turtle_go(&t, 10, 10), t.pen_down = true;
    t.colour = 0x00ff00u;
    CHECK(turtle_fill(&t));
    (void)fieldview_catch_up(&v, &t, t.segments);
    CHECK(at(110, 40) == 0xff00ff00u && at(105, 45) == 0xff00ff00u && at(130, 40) == WHITE); /* inside the square only */
}

static void test_the_turtle_is_drawn_on_the_frame_only(void) {
    static uint32_t px[W * H];
    struct canvas frame = {px, W, H, W};
    struct fieldview_pose pose = {.x = 0, .y = 0, .heading = 0, .colour = 0xff0000u, .pen_down = true};
    struct canvas_rect box;
    uint32_t outside = 0, up = 0, down = 0;
    begin();
    canvas_copy(&frame, 0, 0, &v.picture, (struct canvas_rect){0, 0, W, H});
    fieldview_draw_turtle(&v, &frame, &pose);
    box = fieldview_turtle_box(&v, 0, 0);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool in = x >= box.x && x < box.x + box.w && y >= box.y && y < box.y + box.h;
            outside += !in && px[y * W + x] != WHITE ? 1u : 0u;
            up += in && y < 50 - 16 && px[y * W + x] != WHITE ? 1u : 0u;
            down += in && y > 50 + 16 && px[y * W + x] != WHITE ? 1u : 0u;
        }
    }
    CHECK(outside == 0 && at(100, 50) == WHITE); /* in its square, and not in the picture */
    CHECK(px[50 * W + 100] == 0xffff0000u);      /* the pen's colour on its shell */
    CHECK(up > down * 3u);                       /* the head is where it is going: up */
    pose.heading = 180;
    canvas_copy(&frame, 0, 0, &v.picture, (struct canvas_rect){0, 0, W, H});
    fieldview_draw_turtle(&v, &frame, &pose);
    CHECK(px[(50 + 20) * W + 100] != WHITE && px[(50 - 26) * W + 100] == WHITE); /* turned round: the head is below */
}

static void test_a_hidden_or_far_turtle_is_not_drawn(void) {
    static uint32_t px[W * H];
    struct canvas frame = {px, W, H, W};
    struct fieldview_pose pose = {.hidden = true};
    begin();
    canvas_copy(&frame, 0, 0, &v.picture, (struct canvas_rect){0, 0, W, H});
    fieldview_draw_turtle(&v, &frame, &pose);
    pose = (struct fieldview_pose){.x = 1e9, .y = -1e9};
    fieldview_draw_turtle(&v, &frame, &pose);
    CHECK(memcmp(px, v.picture.px, sizeof px) == 0);
    CHECK(fieldview_turtle_box(&v, 5000, 5000).w == 0);
}

static void test_lines_far_outside_the_field_are_harmless(void) {
    begin();
    (void)turtle_go(&t, 20000, 20000), (void)turtle_go(&t, -20000, 20000), (void)turtle_go(&t, -20000, -20000), (void)turtle_go(&t, 0, 0);
    (void)fieldview_catch_up(&v, &t, t.segments);
    CHECK(v.drawn == 4 && at(150, 0) != 0);
}

static void test_union(void) {
    struct canvas_rect a = {10, 10, 10, 10}, b = {30, 5, 5, 40}, none = {0, 0, 0, 0}, u = fieldview_union(a, b);
    CHECK(u.x == 10 && u.y == 5 && u.w == 25 && u.h == 40);
    u = fieldview_union(none, a);
    CHECK(u.x == 10 && u.w == 10);
    u = fieldview_union(a, none);
    CHECK(u.x == 10 && u.w == 10);
}

int main(void) {
    RUN(test_a_white_field);
    RUN(test_the_middle_is_the_turtles_home);
    RUN(test_lines_are_added_once);
    RUN(test_a_wipe_starts_again);
    RUN(test_the_grid);
    RUN(test_colour_poured);
    RUN(test_the_turtle_is_drawn_on_the_frame_only);
    RUN(test_a_hidden_or_far_turtle_is_not_drawn);
    RUN(test_lines_far_outside_the_field_are_harmless);
    RUN(test_union);
    fieldview_end(&v);
    return check_failures != 0;
}
