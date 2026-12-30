/* picker: a region dragged, a window clicked, Space between the two, Escape, and the drag that takes nothing. */
#include "picker.h"

#include "check.h"
#include "keytext.h"

#define W 1280
#define H 720

static const struct canvas_rect windows[2] = {{100, 100, 300, 200}, {0, 0, 800, 600}};

static bool is(struct canvas_rect r, int32_t x, int32_t y, int32_t w, int32_t h) {
    return r.x == x && r.y == y && r.w == w && r.h == h;
}

static void test_a_region_is_dragged(void) {
    struct picker p;
    picker_init(&p, false, windows, 2, W, H);
    CHECK(picker_pointer(&p, 50, 60, false) == PICKER_SAME && picker_marked(&p).w == 0);
    CHECK(picker_pointer(&p, 50, 60, true) == PICKER_CHANGED && picker_pointer(&p, 250, 160, true) == PICKER_CHANGED);
    CHECK(is(picker_marked(&p), 50, 60, 200, 100));
    CHECK(picker_pointer(&p, 300, 200, false) == PICKER_TAKEN && is(picker_marked(&p), 50, 60, 250, 140));
}

static void test_a_region_is_kept_on_the_screen(void) {
    struct picker p;
    picker_init(&p, false, NULL, 0, W, H);
    CHECK(picker_pointer(&p, 1200, 700, true) == PICKER_CHANGED && picker_pointer(&p, 5000, -40, true) == PICKER_CHANGED);
    CHECK(is(picker_marked(&p), 1200, 0, 79, 700));
}

static void test_a_drag_of_no_area_takes_nothing(void) {
    struct picker p;
    picker_init(&p, false, windows, 2, W, H);
    CHECK(picker_pointer(&p, 50, 60, true) == PICKER_CHANGED);
    CHECK(picker_pointer(&p, 50, 60, false) == PICKER_CHANGED && picker_marked(&p).w == 0); /* a click: marking goes on */
    CHECK(picker_pointer(&p, 70, 60, true) == PICKER_CHANGED && picker_pointer(&p, 170, 60, true) == PICKER_CHANGED);
    CHECK(picker_pointer(&p, 170, 60, false) == PICKER_CHANGED && picker_marked(&p).w == 0); /* along one row: no area */
    CHECK(picker_pointer(&p, 10, 10, true) == PICKER_CHANGED && picker_pointer(&p, 20, 20, false) == PICKER_TAKEN);
}

static void test_a_window_is_clicked(void) {
    struct picker p;
    picker_init(&p, true, windows, 2, W, H);
    CHECK(picker_pointer(&p, 150, 150, false) == PICKER_CHANGED && is(picker_marked(&p), 100, 100, 300, 200));
    CHECK(picker_pointer(&p, 50, 50, false) == PICKER_CHANGED && is(picker_marked(&p), 0, 0, 800, 600));
    CHECK(picker_pointer(&p, 50, 50, true) == PICKER_CHANGED && picker_pointer(&p, 50, 50, false) == PICKER_TAKEN);
    CHECK(is(picker_marked(&p), 0, 0, 800, 600));
}

static void test_no_windows_is_the_whole_screen(void) {
    struct picker p;
    picker_init(&p, true, NULL, 0, W, H);
    CHECK(picker_pointer(&p, 900, 650, true) == PICKER_CHANGED && picker_pointer(&p, 900, 650, false) == PICKER_TAKEN);
    CHECK(is(picker_marked(&p), 0, 0, W, H));
}

static void test_space_and_escape(void) {
    struct picker p;
    picker_init(&p, false, windows, 2, W, H);
    CHECK(picker_pointer(&p, 150, 150, true) == PICKER_CHANGED && picker_pointer(&p, 200, 200, true) == PICKER_CHANGED);
    CHECK(picker_key(&p, KEY_SPACE) == PICKER_CHANGED && p.by_window && is(picker_marked(&p), 100, 100, 300, 200));
    CHECK(picker_key(&p, KEY_SPACE) == PICKER_CHANGED && !p.by_window && picker_marked(&p).w == 0); /* the drag was dropped */
    CHECK(picker_key(&p, 'a') == PICKER_SAME && picker_key(&p, KEY_RETURN) == PICKER_SAME && !p.by_window);
    CHECK(picker_key(&p, KEY_ESCAPE) == PICKER_CANCELLED);
}

int main(void) {
    RUN(test_a_region_is_dragged);
    RUN(test_a_region_is_kept_on_the_screen);
    RUN(test_a_drag_of_no_area_takes_nothing);
    RUN(test_a_window_is_clicked);
    RUN(test_no_windows_is_the_whole_screen);
    RUN(test_space_and_escape);
    return check_failures != 0;
}
