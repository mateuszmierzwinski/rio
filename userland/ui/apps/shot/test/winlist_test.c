/* winlist: the server's pid, the windows' rectangles clipped to the screen, the lines skipped, the topmost at a point. */
#include "winlist.h"

#include <string.h>

#include "check.h"

#define W 1280
#define H 720

static uint32_t parse(const char *text, struct canvas_rect *out, uint32_t room) {
    return winlist_parse(text, strlen(text), W, H, out, room);
}

static bool is(struct canvas_rect r, int32_t x, int32_t y, int32_t w, int32_t h) {
    return r.x == x && r.y == y && r.w == w && r.h == h;
}

static void test_the_pid(void) {
    static const char status[] = "pid: 412\ncomposing: on a processor (canvas)\nscreen: 1280x720\n";
    CHECK(winlist_server_pid(status, sizeof status - 1) == 412);
    CHECK(winlist_server_pid("pid: 77", 7) == 77);
}

static void test_no_pid(void) {
    CHECK(winlist_server_pid(NULL, 0) == 0 && winlist_server_pid("", 0) == 0);
    CHECK(winlist_server_pid("pid: 1\n", 7) == 0 && winlist_server_pid("pid: 0\n", 7) == 0);
    CHECK(winlist_server_pid("pid: -5\n", 8) == 0 && winlist_server_pid("pid: 12x\n", 9) == 0);
    CHECK(winlist_server_pid("pid: 99999999999\n", 17) == 0 && winlist_server_pid("PID: 44\n", 8) == 0);
    CHECK(winlist_server_pid("pid: 412\n", 4) == 0); /* only the bytes given are read */
}

static void test_windows_in_order_and_clipped(void) {
    struct canvas_rect w[8];
    CHECK(parse("100 50 640 480\n0 0 1280 720\n", w, 8) == 2);
    CHECK(is(w[0], 100, 50, 640, 480) && is(w[1], 0, 0, 1280, 720));
    CHECK(parse("-20 -10 100 100\n1200 700 300 300\n", w, 8) == 2);
    CHECK(is(w[0], 0, 0, 80, 90) && is(w[1], 1200, 700, 80, 20));
    CHECK(parse("5\t6  7 8\r\n9 9 9 9", w, 8) == 2 && is(w[0], 5, 6, 7, 8) && is(w[1], 9, 9, 9, 9));
}

static void test_lines_that_are_skipped(void) {
    struct canvas_rect w[8];
    CHECK(parse("", w, 8) == 0 && winlist_parse(NULL, 5, W, H, w, 8) == 0);
    CHECK(parse("3 412 Calculator\n1 2 3\n1 2 3 4 5\nx 1 2 3\n1 2 3 4x\n", w, 8) == 0);
    CHECK(parse("10 10 0 50\n10 10 50 -5\n2000 10 50 50\n10 -500 50 50\n", w, 8) == 0);
    CHECK(parse("1 2 3 4\n\n\n  \n5 6 7 8\n", w, 8) == 2);
    CHECK(parse("1 2 3 4\n5 6 7 8\n9 9 9 9\n", w, 2) == 2); /* no more than there is room for */
    CHECK(parse("1 2 3 4\n", w, 0) == 0);
}

static void test_the_topmost_at_a_point(void) {
    struct canvas_rect w[2] = {{100, 100, 200, 200}, {0, 0, 640, 480}};
    CHECK(is(winlist_at(w, 2, 150, 150, W, H), 100, 100, 200, 200));
    CHECK(is(winlist_at(w, 2, 50, 50, W, H), 0, 0, 640, 480));
    CHECK(is(winlist_at(w, 2, 299, 299, W, H), 100, 100, 200, 200) && is(winlist_at(w, 2, 300, 300, W, H), 0, 0, 640, 480));
}

static void test_no_window_is_the_whole_screen(void) {
    struct canvas_rect w[1] = {{100, 100, 200, 200}};
    CHECK(is(winlist_at(w, 1, 900, 600, W, H), 0, 0, W, H));
    CHECK(is(winlist_at(NULL, 3, 10, 10, W, H), 0, 0, W, H) && is(winlist_at(w, 0, 150, 150, W, H), 0, 0, W, H));
}

int main(void) {
    RUN(test_the_pid);
    RUN(test_no_pid);
    RUN(test_windows_in_order_and_clipped);
    RUN(test_lines_that_are_skipped);
    RUN(test_the_topmost_at_a_point);
    RUN(test_no_window_is_the_whole_screen);
    return check_failures != 0;
}
