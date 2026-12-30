/* layout: every part stands inside the window and on nothing else, at the
 * window's first size and at its least; a press in a part's middle is that
 * part; the layers' list and its scrolling; a slider's arithmetic; the
 * dialog; the status line's words. */
#include "layout.h"

#include <string.h>

#include "check.h"
#include "commands.h"

#define DOC_SIDE_MAX_FOR_TEST 8192 /* the longest numbers a picture's size has */

static const struct layout start = {LAYOUT_START_W, LAYOUT_START_H, 3, 0};
static const struct layout least = {LAYOUT_LEAST_W, LAYOUT_LEAST_H, 3, 0};

static bool inside(struct canvas_rect inner, struct canvas_rect outer) {
    return inner.w > 0 && inner.h > 0 && inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}

static bool apart(struct canvas_rect a, struct canvas_rect b) {
    return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}

/* How many of a part there are in a layout. */
static uint32_t count_of(const struct layout *l, enum layout_part part) {
    uint32_t count = 0;
    while (count < 100u && (layout_box(l, part, count).w > 0 || (part == PART_LAYER && count < l->layers))) {
        count++;
    }
    return part == PART_EYE ? l->layers : count;
}

/* Whether one part's box is allowed to lie in another's: an eye in its layer's row, anything of the layers in their panel. */
static bool may_share(enum layout_part a, enum layout_part b) {
    return a == b || a == PART_LAYERS_PANEL || b == PART_LAYERS_PANEL || (a == PART_EYE && b == PART_LAYER) ||
           (a == PART_LAYER && b == PART_EYE);
}

static void every_part_has_its_own_place(const struct layout *l) {
    struct canvas_rect content = {0, LAYOUT_TOP, l->width, l->height - LAYOUT_TOP - LAYOUT_STATUS_H};
    for (unsigned a = PART_NOTHING + 1; a < PARTS; a++) {
        for (uint32_t i = 0; i < count_of(l, (enum layout_part)a); i++) {
            struct canvas_rect box = layout_box(l, (enum layout_part)a, i);
            CHECK(inside(box, content));
            for (unsigned b = a; b < PARTS; b++) {
                for (uint32_t j = 0; j < count_of(l, (enum layout_part)b); j++) {
                    bool same = a == b && i == j;
                    CHECK(same || may_share((enum layout_part)a, (enum layout_part)b) || apart(box, layout_box(l, (enum layout_part)b, j)));
                    CHECK(same || a != b || apart(box, layout_box(l, (enum layout_part)b, j)));
                }
            }
        }
    }
}

static void test_every_part_has_its_own_place(void) {
    every_part_has_its_own_place(&start);
    every_part_has_its_own_place(&least);
    CHECK(count_of(&start, PART_TOOL) == TOOLS && count_of(&least, PART_TOOL) == TOOLS);
    CHECK(count_of(&start, PART_OPTION) == LAYOUT_OPTIONS && count_of(&start, PART_SWATCH) == LAYOUT_SWATCHES);
    CHECK(count_of(&start, PART_LAYER_BUTTON) == LAYOUT_LAYER_BUTTONS && count_of(&start, PART_CANVAS) == 1);
    CHECK(LAYOUT_START_W <= 1100 && LAYOUT_START_H <= 620); /* the board's screen is 1280 x 720 */
    CHECK(layout_box(&least, PART_CANVAS, 0).w >= 400 && layout_box(&least, PART_CANVAS, 0).h >= 300);
}

static void test_parts_that_are_not_there(void) {
    CHECK(layout_box(&start, PART_TOOL, TOOLS).w == 0 && layout_box(&start, PART_SWATCH, LAYOUT_SWATCHES).w == 0);
    CHECK(layout_box(&start, PART_NOTHING, 0).w == 0 && layout_box(&start, PARTS, 0).w == 0 && layout_box(&start, PART_CANVAS, 1).w == 0);
    CHECK(layout_box(&start, PART_LAYER, 3).w == 0 && layout_box(&start, PART_EYE, 3).w == 0);
    CHECK(layout_box(&start, (enum layout_part)999, 0).w == 0);
}

static void test_a_press_in_the_middle_of_a_part(void) {
    for (unsigned part = PART_NOTHING + 1; part < PART_LAYERS_PANEL; part++) {
        for (uint32_t i = 0; i < count_of(&start, (enum layout_part)part); i++) {
            struct canvas_rect box = layout_box(&start, (enum layout_part)part, i);
            /* A layer's row is pressed right of its eye. */
            struct layout_hit hit = layout_hit_at(&start, box.x + (part == PART_LAYER ? box.w - 4 : box.w / 2), box.y + box.h / 2);
            CHECK(hit.part == (enum layout_part)part && hit.index == i);
        }
    }
}

static void test_presses_on_nothing(void) {
    struct canvas_rect canvas = layout_box(&start, PART_CANVAS, 0), panel = layout_box(&start, PART_LAYERS_PANEL, 0);
    CHECK(layout_hit_at(&start, 5, LAYOUT_TOP - 1).part == PART_NOTHING);       /* the menu bar is not the layout's */
    CHECK(layout_hit_at(&start, -1, -1).part == PART_NOTHING && layout_hit_at(&start, 5000, 5000).part == PART_NOTHING);
    CHECK(layout_hit_at(&start, 5, start.height - 2).part == PART_NOTHING);     /* the status line */
    CHECK(layout_hit_at(&start, canvas.x, canvas.y).part == PART_CANVAS);
    CHECK(layout_hit_at(&start, canvas.x + canvas.w - 1, canvas.y + canvas.h - 1).part == PART_CANVAS);
    CHECK(layout_hit_at(&start, canvas.x - 1, canvas.y).part != PART_CANVAS);
    CHECK(layout_hit_at(&start, canvas.x + canvas.w, canvas.y).part != PART_CANVAS);
    CHECK(layout_hit_at(&start, panel.x + 3, panel.y + 3).part == PART_LAYERS_PANEL); /* the panel where it has nothing else */
}

static void test_the_layers_list(void) {
    struct layout many = {LAYOUT_START_W, LAYOUT_START_H, 30, 0};
    uint32_t rows = layout_rows(&start);
    CHECK(rows >= 8 && layout_rows(&least) >= 6 && rows < 30);
    CHECK(layout_box(&start, PART_LAYER, 2).y < layout_box(&start, PART_LAYER, 1).y); /* the top layer is the first row */
    CHECK(layout_box(&start, PART_LAYER, 1).y < layout_box(&start, PART_LAYER, 0).y);
    CHECK(layout_box(&start, PART_EYE, 1).x == layout_box(&start, PART_LAYER, 1).x && layout_box(&start, PART_EYE, 1).w < 30);
    CHECK(layout_box(&many, PART_LAYER, 29).w > 0 && layout_box(&many, PART_LAYER, 30 - rows).w > 0);
    CHECK(layout_box(&many, PART_LAYER, 29 - rows).w == 0 && layout_box(&many, PART_LAYER, 0).w == 0); /* scrolled out */
    CHECK(layout_box(&many, PART_LAYER, 29 - rows + 1).y + LAYOUT_ROW_H <= layout_box(&many, PART_LAYER_OPACITY, 0).y);
    many.scroll = 30 - rows;
    CHECK(layout_box(&many, PART_LAYER, 0).w > 0 && layout_box(&many, PART_LAYER, 29).w == 0);
    CHECK(layout_box(&many, PART_LAYER, rows - 1).y == layout_box(&start, PART_LAYER, 2).y);
}

static void test_scrolling_to_a_layer(void) {
    struct layout many = {LAYOUT_START_W, LAYOUT_START_H, 30, 0};
    uint32_t rows = layout_rows(&many);
    CHECK(layout_scroll_to(&many, 29) == 0 && layout_scroll_to(&many, 30 - rows) == 0); /* in sight: not moved */
    CHECK(layout_scroll_to(&many, 29 - rows) == 1 && layout_scroll_to(&many, 0) == 30 - rows);
    many.scroll = 30 - rows;
    CHECK(layout_scroll_to(&many, 0) == 30 - rows && layout_scroll_to(&many, 29) == 0 && layout_scroll_to(&many, 28) == 1);
    many.scroll = 500; /* past the end: brought back */
    CHECK(layout_scroll_to(&many, 0) == 30 - rows);
    CHECK(layout_scroll_to(&start, 0) == 0 && layout_scroll_to(&start, 99) == 0); /* all in sight, and a layer that is none */
}

static void test_a_slider(void) {
    struct canvas_rect track = {100, 10, 101, 18};
    CHECK(layout_slider_value(track, 100, 0, 100) == 0 && layout_slider_value(track, 200, 0, 100) == 100);
    CHECK(layout_slider_value(track, 150, 0, 100) == 50 && layout_slider_value(track, 137, 0, 100) == 37);
    CHECK(layout_slider_value(track, -9999, 0, 100) == 0 && layout_slider_value(track, 9999, 0, 100) == 100);
    CHECK(layout_slider_value(track, INT32_MIN, -180, 180) == -180 && layout_slider_value(track, INT32_MAX, -180, 180) == 180);
    CHECK(layout_slider_value(track, 150, -180, 180) == 0 && layout_slider_value(track, 150, 1, 8192) == 4097); /* 4096.5 rounded */
    CHECK(layout_slider_value(track, 150, 7, 7) == 7);
    CHECK(layout_slider_value((struct canvas_rect){100, 10, 0, 18}, 150, 0, 100) == 100); /* a track of no length: an end */
    CHECK(layout_slider_knob(track, 0, 0, 100) == 100 && layout_slider_knob(track, 100, 0, 100) == 200);
    CHECK(layout_slider_knob(track, 50, 0, 100) == 150 && layout_slider_knob(track, 0, -180, 180) == 150);
    CHECK(layout_slider_knob(track, -5, 0, 100) == 100 && layout_slider_knob(track, 500, 0, 100) == 200);
    CHECK(layout_slider_knob(track, 7, 7, 7) == 100);
    for (int32_t value = 0; value <= 100; value++) { /* where the knob stands is the value again */
        CHECK(layout_slider_value(track, layout_slider_knob(track, value, 0, 100), 0, 100) == value);
    }
}

static void test_the_tracks(void) {
    struct canvas_rect box = layout_box(&start, PART_OPTION, OPTION_HARDNESS), track = layout_track(&start, PART_OPTION, OPTION_HARDNESS);
    CHECK(inside(track, box) && track.x > box.x + 60 && track.w >= 80); /* room for the word and the number before it */
    box = layout_box(&start, PART_LAYER_OPACITY, 0), track = layout_track(&start, PART_LAYER_OPACITY, 0);
    CHECK(inside(track, box) && track.w >= 80);
    CHECK(layout_track(&start, PART_OPTION, LAYOUT_OPTIONS).w == 0 && layout_track(&start, PART_TOOL, 0).w == 0);
}

static void test_names_and_ranges(void) {
    int32_t from = -1, to = -1;
    layout_option_range(OPTION_SIZE, &from, &to);
    CHECK(from == 1 && to == 200 && strcmp(layout_option_name(OPTION_SIZE), "Size") == 0);
    layout_option_range(OPTION_TOLERANCE, &from, &to);
    CHECK(from == 0 && to == 255);
    layout_option_range(LAYOUT_OPTIONS, &from, &to);
    CHECK(from == 0 && to == 0 && layout_option_name(LAYOUT_OPTIONS)[0] == '\0');
    CHECK(strcmp(layout_button_name(BUTTON_MERGE), "Merge down") == 0 && layout_button_name(LAYOUT_LAYER_BUTTONS)[0] == '\0');
    CHECK(layout_swatch(0) == 0xff000000u && layout_swatch(4) == 0xffffffffu && layout_swatch(LAYOUT_SWATCHES) == 0xff000000u);
    for (uint32_t i = 0; i < LAYOUT_SWATCHES; i++) {
        CHECK((layout_swatch(i) >> 24) == 0xffu);
        for (uint32_t j = 0; j < i; j++) {
            CHECK(layout_swatch(i) != layout_swatch(j));
        }
    }
}

static void the_dialog_stands_in(const struct layout *l, uint32_t sliders) {
    struct canvas_rect window = {0, LAYOUT_TOP, l->width, l->height - LAYOUT_TOP}, box = layout_dialog(l, sliders);
    struct canvas_rect apply = layout_dialog_button(l, sliders, DIALOG_APPLY), cancel = layout_dialog_button(l, sliders, DIALOG_CANCEL);
    CHECK(inside(box, window) && inside(apply, box) && inside(cancel, box) && apart(apply, cancel));
    for (uint32_t i = 0; i < sliders; i++) {
        struct canvas_rect track = layout_dialog_track(l, sliders, i);
        struct layout_dialog_hit hit = layout_dialog_hit(l, sliders, track.x + 3, track.y + 3);
        CHECK(inside(track, box) && apart(track, apply) && apart(track, cancel) && track.w >= 150);
        CHECK(hit.part == DIALOG_SLIDER && hit.index == i);
        CHECK(layout_dialog_hit(l, sliders, box.x + 20, track.y + 3).part == DIALOG_SLIDER); /* its word is its row too */
        CHECK(i == 0 || apart(track, layout_dialog_track(l, sliders, i - 1u)));
    }
    CHECK(layout_dialog_hit(l, sliders, apply.x + 5, apply.y + 5).part == DIALOG_APPLY);
    CHECK(layout_dialog_hit(l, sliders, cancel.x + 5, cancel.y + 5).part == DIALOG_CANCEL);
    CHECK(layout_dialog_hit(l, sliders, box.x + 5, box.y + 5).part == DIALOG_NOTHING); /* its head */
    CHECK(layout_dialog_hit(l, sliders, box.x - 1, box.y + 5).part == DIALOG_OUTSIDE);
    CHECK(layout_dialog_hit(l, sliders, box.x + 5, box.y + box.h).part == DIALOG_OUTSIDE);
}

static void test_the_dialog(void) {
    for (uint32_t sliders = 0; sliders <= LAYOUT_DIALOG_SLIDERS; sliders++) {
        the_dialog_stands_in(&start, sliders);
        the_dialog_stands_in(&least, sliders);
    }
    CHECK(layout_dialog_track(&start, 2, 2).w == 0 && layout_dialog_track(&start, 9, LAYOUT_DIALOG_SLIDERS).w == 0);
    CHECK(layout_dialog(&start, 99).h == layout_dialog(&start, LAYOUT_DIALOG_SLIDERS).h); /* never more rows than it has */
    CHECK(layout_dialog_button(&start, 2, DIALOG_SLIDER).w == 0 && layout_dialog_button(&start, 2, DIALOG_OUTSIDE).w == 0);
}

static void test_the_status_line(void) {
    struct layout_status status = {800, 600, 1000, "Brush", "Layer 2", "", false, ""};
    char line[LAYOUT_STATUS], where[LAYOUT_POSITION];
    layout_status_text(&status, line);
    CHECK(strcmp(line, "800 x 600   100%   Brush   Layer 2   (not saved)   ") == 0);
    status.zoom = 125, status.name = "sea.rimg", status.changed = true, status.note = "Saved.";
    layout_status_text(&status, line);
    CHECK(strcmp(line, "800 x 600   12.5%   Brush   Layer 2   sea.rimg (changed)   Saved.") == 0);
    status.zoom = 16000, status.width = DOC_SIDE_MAX_FOR_TEST, status.height = DOC_SIDE_MAX_FOR_TEST;
    status.name = "a name as long as a file's name is ever likely to be and then a good deal longer than that.rimg";
    status.note = "and a note that goes on and on, far past what the status line has any room to show to anybody at all";
    status.layer = "a layer's name of thirty-one ch";
    layout_status_text(&status, line);
    CHECK(strlen(line) < LAYOUT_STATUS - 1u && strstr(line, "1600%") != NULL); /* everything cut to fit, nothing lost off the end */
    layout_position_text(true, (struct draw_point){312, 207}, where);
    CHECK(strcmp(where, "312, 207") == 0);
    layout_position_text(false, (struct draw_point){312, 207}, where);
    CHECK(where[0] == '\0');
    layout_position_text(true, (struct draw_point){INT32_MIN, INT32_MIN}, where);
    CHECK(strlen(where) < LAYOUT_POSITION);
}

int main(void) {
    RUN(test_every_part_has_its_own_place);
    RUN(test_parts_that_are_not_there);
    RUN(test_a_press_in_the_middle_of_a_part);
    RUN(test_presses_on_nothing);
    RUN(test_the_layers_list);
    RUN(test_scrolling_to_a_layer);
    RUN(test_a_slider);
    RUN(test_the_tracks);
    RUN(test_names_and_ranges);
    RUN(test_the_dialog);
    RUN(test_the_status_line);
    return check_failures != 0;
}
