/* layout: every part inside the window and none over another, presses found, knobs and settings there and back, the scroll. */
#include "layout.h"

#include <math.h>

#include "check.h"

static bool overlap(struct canvas_rect a, struct canvas_rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static uint32_t how_many(enum layout_part part) {
    uint32_t n = 0;
    while (layout_box(part, n).w != 0) {
        n++;
    }
    return n;
}

static void test_parts_are_inside_and_apart(void) {
    for (int a = LAYOUT_NOTHING + 1; a < LAYOUT_PARTS; a++) {
        for (uint32_t i = 0; i < how_many((enum layout_part)a); i++) {
            struct canvas_rect r = layout_box((enum layout_part)a, i);
            CHECK(r.x >= 0 && r.y >= 48 && r.x + r.w <= LAYOUT_W && r.y + r.h <= LAYOUT_H && r.h > 0);
            for (int b = LAYOUT_NOTHING + 1; b < LAYOUT_PARTS; b++) {
                for (uint32_t j = 0; j < how_many((enum layout_part)b); j++) {
                    CHECK((a == b && i == j) || !overlap(r, layout_box((enum layout_part)b, j)));
                }
            }
        }
    }
    CHECK(how_many(LAYOUT_PRESET) == LAYOUT_PRESETS && how_many(LAYOUT_SLIDER) == LAYOUT_SLIDERS && how_many(LAYOUT_ROW) == LAYOUT_ROWS);
    CHECK(how_many(LAYOUT_PLAY) == 1 && how_many(LAYOUT_NOTHING) == 0 && how_many(LAYOUT_PARTS) == 0);
    CHECK(layout_sheet(0).w != 0 && layout_sheet(2).y + layout_sheet(2).h <= LAYOUT_H && layout_sheet(3).w == 0);
}

static bool hit_is(enum layout_part part, uint32_t index) {
    struct canvas_rect r = layout_box(part, index);
    struct layout_hit middle = layout_at(r.x + r.w / 2, r.y + r.h / 2), corner = layout_at(r.x, r.y);
    struct layout_hit last = layout_at(r.x + r.w - 1, r.y + r.h - 1);
    return middle.part == part && middle.index == index && corner.part == part && corner.index == index && last.part == part;
}

static void test_presses(void) {
    CHECK(hit_is(LAYOUT_PREVIOUS, 0) && hit_is(LAYOUT_PLAY, 0) && hit_is(LAYOUT_STOP, 0) && hit_is(LAYOUT_NEXT, 0));
    CHECK(hit_is(LAYOUT_SHUFFLE, 0) && hit_is(LAYOUT_REPEAT, 0) && hit_is(LAYOUT_SEEK, 0) && hit_is(LAYOUT_VOLUME, 0));
    CHECK(hit_is(LAYOUT_SWITCH, 0) && hit_is(LAYOUT_PRESET, 0) && hit_is(LAYOUT_PRESET, LAYOUT_PRESETS - 1u));
    CHECK(hit_is(LAYOUT_SLIDER, 0) && hit_is(LAYOUT_SLIDER, 10) && hit_is(LAYOUT_ROW, 0) && hit_is(LAYOUT_ROW, LAYOUT_ROWS - 1u));
    CHECK(layout_at(-5, -5).part == LAYOUT_NOTHING && layout_at(LAYOUT_W, LAYOUT_H).part == LAYOUT_NOTHING);
    CHECK(layout_at(INT32_MAX, INT32_MIN).part == LAYOUT_NOTHING);
    CHECK(!hit_is(LAYOUT_TITLE, 0) && !hit_is(LAYOUT_SPECTRUM, 0) && !hit_is(LAYOUT_NOTE, 0)); /* nothing to press there */
}

static void test_sliders(void) {
    struct canvas_rect t = layout_slider_track(3), column = layout_box(LAYOUT_SLIDER, 3);
    CHECK(t.x >= column.x && t.x + t.w <= column.x + column.w && t.y >= column.y && t.y + t.h <= column.y + column.h);
    CHECK(layout_slider_track(LAYOUT_SLIDERS).w == 0);
    for (int db = -12; db <= 12; db++) {
        CHECK(layout_db_at(layout_knob_y((float)db)) == (float)db);
    }
    CHECK(layout_db_at(t.y - 500) == 12.0f && layout_db_at(t.y + t.h + 500) == -12.0f && layout_db_at(t.y + t.h / 2) == 0.0f);
    CHECK(layout_knob_y(99.0f) == t.y && layout_knob_y(-99.0f) == t.y + t.h && layout_knob_y(NAN) == t.y + t.h / 2);
}

static void test_volume(void) {
    struct canvas_rect box = layout_box(LAYOUT_VOLUME, 0);
    for (uint32_t v = 0; v <= 100; v++) {
        CHECK(layout_volume_at(layout_volume_x(v)) == v);
    }
    CHECK(layout_volume_at(box.x - 100) == 0 && layout_volume_at(box.x + box.w + 100) == 100);
    CHECK(layout_volume_x(1000) == layout_volume_x(100) && layout_volume_x(100) < box.x + box.w && layout_volume_x(0) > box.x);
}

static void test_seek(void) {
    struct canvas_rect bar = layout_box(LAYOUT_SEEK, 0);
    CHECK(layout_seek_at(bar.x, 200000) == 0 && layout_seek_at(bar.x + bar.w, 200000) == 200000);
    CHECK(layout_seek_at(bar.x + bar.w / 2, 200000) == 100000 && layout_seek_at(bar.x - 9, 200000) == 0);
    CHECK(layout_seek_at(bar.x + bar.w + 9, 200000) == 200000);
    CHECK(layout_seek_at(bar.x + bar.w / 2, 0) == 0 && layout_seek_at(bar.x + bar.w / 2, -1) == 0); /* a length not known */
    CHECK(layout_seek_at(bar.x + bar.w, INT64_MAX) > INT64_MAX / 2);                                  /* and nothing overflows */
    CHECK(layout_seek_filled(0, 1000) == 0 && layout_seek_filled(500, 1000) == bar.w / 2 && layout_seek_filled(2000, 1000) == bar.w);
    CHECK(layout_seek_filled(500, 0) == 0 && layout_seek_filled(-5, 1000) == 0 && layout_seek_filled(5, -1) == 0);
}

static void test_scroll(void) {
    CHECK(layout_scroll(0, 5, 3) == 0 && layout_scroll(0, 0, -1) == 0); /* all of it shows: nowhere to go */
    CHECK(layout_scroll(0, 30, 3) == 3 && layout_scroll(3, 30, -9) == 0 && layout_scroll(20, 30, 9) == 30 - LAYOUT_ROWS);
    CHECK(layout_scroll(4000000000u, 30, INT32_MAX) == 30 - LAYOUT_ROWS && layout_scroll(0, 30, INT32_MIN) == 0);
    CHECK(layout_scroll_to(0, 30, 4) == 0 && layout_scroll_to(0, 30, LAYOUT_ROWS) == 1 && layout_scroll_to(10, 30, 3) == 3);
    CHECK(layout_scroll_to(0, 30, 29) == 30 - LAYOUT_ROWS && layout_scroll_to(25, 4, 0) == 0);
}

int main(void) {
    test_parts_are_inside_and_apart();
    test_presses();
    test_sliders();
    test_volume();
    test_seek();
    test_scroll();
    return failures != 0;
}
