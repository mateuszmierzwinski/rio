/* panel: every part of the window in its place for pictures of any size, a
 * press found by the part it is on, the keys that are commands, the status
 * line's words. */
#include "panel.h"

#include <string.h>

#include "check.h"

static bool inside(struct canvas_rect outer, struct canvas_rect r) {
    return r.w > 0 && r.h > 0 && r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}

static bool apart(struct canvas_rect a, struct canvas_rect b) {
    return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}

/* Every box of the window of a width x height picture, the picture's first; how many there are. */
static uint32_t all_boxes(int32_t width, int32_t height, struct canvas_rect *box) {
    uint32_t n = 0;
    box[n++] = panel_picture_box(width, height);
    for (uint32_t i = 0; i < TOOLS; i++) {
        box[n++] = panel_tool_box(i);
    }
    for (uint32_t i = 0; i < PANEL_WIDTHS; i++) {
        box[n++] = panel_width_box(i);
    }
    for (uint32_t i = 0; i < PANEL_SWATCHES; i++) {
        box[n++] = panel_swatch_box(height, i);
    }
    box[n++] = panel_filled_box();
    box[n++] = panel_colour_box(height);
    box[n++] = panel_status_box(width, height);
    return n;
}

/* Nothing lies over anything else, above the menu bar's foot, or outside the window. */
static void check_the_layout(int32_t width, int32_t height) {
    struct canvas_rect box[64], window = panel_window(width, height);
    uint32_t n = all_boxes(width, height, box);
    window.y = PANEL_TOP, window.h -= PANEL_TOP;
    for (uint32_t i = 0; i < n; i++) {
        CHECK(inside(window, box[i]));
        for (uint32_t j = i + 1u; j < n; j++) {
            CHECK(apart(box[i], box[j]));
        }
    }
}

static void test_the_layout(void) {
    struct canvas_rect window = panel_window(640, 480), small = panel_window(1, 1);
    check_the_layout(640, 480);
    check_the_layout(1024, 768);
    check_the_layout(1, 1); /* a picture smaller than the strip beside it */
    check_the_layout(900, 20);
    check_the_layout(20, 700);
    CHECK(window.x == 0 && window.y == 0 && window.w == 766 && window.h == 616);
    CHECK(small.w >= 400 && small.h >= 380 && small.w == panel_window(300, 200).w); /* never smaller than its own parts need */
    CHECK(panel_window(1024, 768).w <= 2048 && panel_window(1024, 768).h <= 2048); /* a window's side at the most */
    CHECK(panel_picture_box(640, 480).w == 640 && panel_picture_box(640, 480).h == 480);
}

static bool is_hit(struct panel_hit hit, enum panel_part part, uint32_t index) {
    return hit.part == part && hit.index == index;
}

static struct panel_hit middle_of(struct canvas_rect box) {
    return panel_hit_at(640, 480, box.x + box.w / 2, box.y + box.h / 2);
}

static void test_presses(void) {
    struct canvas_rect picture = panel_picture_box(640, 480), last = panel_swatch_box(480, PANEL_SWATCHES - 1u);
    struct panel_hit hit = panel_hit_at(640, 480, picture.x + 5, picture.y + 7);
    CHECK(hit.part == PART_PICTURE && hit.x == 5 && hit.y == 7);
    hit = panel_hit_at(640, 480, picture.x + 639, picture.y + 479);
    CHECK(hit.part == PART_PICTURE && hit.x == 639 && hit.y == 479);
    CHECK(panel_hit_at(640, 480, picture.x + 640, picture.y).part == PART_NOTHING); /* one past its edges */
    CHECK(panel_hit_at(640, 480, picture.x, picture.y + 480).part == PART_NOTHING);
    CHECK(panel_hit_at(640, 480, picture.x - 1, picture.y).part == PART_NOTHING && panel_hit_at(640, 480, picture.x, picture.y - 1).part == PART_NOTHING);
    for (uint32_t i = 0; i < TOOLS; i++) {
        CHECK(is_hit(middle_of(panel_tool_box(i)), PART_TOOL, i));
    }
    for (uint32_t i = 0; i < PANEL_WIDTHS; i++) {
        CHECK(is_hit(middle_of(panel_width_box(i)), PART_WIDTH, i));
    }
    for (uint32_t i = 0; i < PANEL_SWATCHES; i++) {
        CHECK(is_hit(middle_of(panel_swatch_box(480, i)), PART_SWATCH, i));
    }
    CHECK(is_hit(middle_of(panel_filled_box()), PART_FILLED, 0));
    CHECK(is_hit(panel_hit_at(640, 480, last.x + last.w - 1, last.y + last.h - 1), PART_SWATCH, PANEL_SWATCHES - 1u));
    CHECK(panel_hit_at(640, 480, last.x + last.w, last.y).part == PART_NOTHING); /* between and beside the boxes */
    CHECK(middle_of(panel_colour_box(480)).part == PART_NOTHING && middle_of(panel_status_box(640, 480)).part == PART_NOTHING);
    CHECK(panel_hit_at(640, 480, 0, 0).part == PART_NOTHING && panel_hit_at(640, 480, -50, -50).part == PART_NOTHING);
    CHECK(panel_hit_at(640, 480, INT32_MAX, INT32_MAX).part == PART_NOTHING && panel_hit_at(640, 480, INT32_MIN, INT32_MIN).part == PART_NOTHING);
    CHECK(panel_hit_at(1, 1, picture.x + 1, picture.y).part == PART_NOTHING); /* beside a picture one pixel wide */
}

static void test_the_tables(void) {
    CHECK(strcmp(panel_tool_name(TOOL_PENCIL), "Pencil") == 0 && strcmp(panel_tool_name(TOOL_PICK), "Pick colour") == 0);
    CHECK(panel_tool_name(TOOLS)[0] == '\0' && panel_tool_name(4000000000u)[0] == '\0');
    for (uint32_t i = 0; i < TOOLS; i++) {
        CHECK(panel_tool_name(i)[0] != '\0');
    }
    CHECK(panel_width(0) == 1 && panel_width(1) == 2 && panel_width(4) == 16 && panel_width(5) == 1 && panel_width(99) == 1);
    CHECK(panel_pen_width(TOOL_PENCIL, 4) == 1 && panel_pen_width(TOOL_BRUSH, 4) == 16 && panel_pen_width(TOOL_ERASER, 2) == 4);
    CHECK(panel_pen_width(TOOL_LINE, 3) == 8 && panel_pen_width(TOOL_RECTANGLE, 0) == 1 && panel_pen_width(TOOL_ELLIPSE, 1) == 2);
    CHECK(panel_pen_width(TOOL_FILL, 4) == 1 && panel_pen_width(TOOL_PICK, 4) == 1 && panel_pen_width(TOOLS, 4) == 1 && panel_pen_width(TOOL_BRUSH, 77) == 1);
    for (uint32_t i = 0; i < PANEL_SWATCHES; i++) {
        CHECK(panel_swatch(i) >> 24 == 0xffu); /* opaque, and no two the same */
        for (uint32_t j = i + 1u; j < PANEL_SWATCHES; j++) {
            CHECK(panel_swatch(i) != panel_swatch(j));
        }
    }
    CHECK(panel_swatch(0) == 0xff000000u && panel_swatch(10) == 0xffffffffu && panel_swatch(PANEL_SWATCHES) == 0xff000000u);
}

static void test_shortcuts(void) {
    CHECK(panel_shortcut('z', false) == COMMAND_UNDO && panel_shortcut('Z', false) == COMMAND_UNDO);
    CHECK(panel_shortcut('z', true) == COMMAND_REDO && panel_shortcut('Z', true) == COMMAND_REDO);
    CHECK(panel_shortcut('y', false) == COMMAND_REDO && panel_shortcut('Y', true) == COMMAND_REDO);
    CHECK(panel_shortcut('s', false) == COMMAND_SAVE && panel_shortcut('S', true) == COMMAND_SAVE_AS);
    CHECK(panel_shortcut('o', false) == COMMAND_OPEN && panel_shortcut('N', false) == COMMAND_NEW);
    CHECK(panel_shortcut('q', false) == COMMAND_NONE && panel_shortcut('1', false) == COMMAND_NONE && panel_shortcut(0, false) == COMMAND_NONE);
    CHECK(panel_shortcut(0xff0du, false) == COMMAND_NONE && panel_shortcut(0xff5au, false) == COMMAND_NONE); /* Return; a key whose low byte is 'Z' */
    CHECK(panel_shortcut(0x1au, false) == COMMAND_NONE && panel_shortcut(0x5au ^ 0x40u, false) == COMMAND_NONE);
    CHECK(panel_shortcut(0xffffffffu, true) == COMMAND_NONE);
}

static void test_the_status_line(void) {
    struct panel_status st = {.x = 312, .y = 207, .over = true, .width = 640, .height = 480, .tool = TOOL_BRUSH, .pen = 2, .name = "", .note = ""};
    char words[PANEL_STATUS], where[PANEL_POSITION];
    char long_name[300], long_note[300];
    panel_status_text(&st, words);
    panel_position_text(&st, where);
    CHECK(strcmp(words, "640 x 480   Brush 4 px   Not saved yet   ") == 0 && strcmp(where, "312, 207") == 0);
    st = (struct panel_status){.x = 5, .y = 5, .width = 32, .height = 16, .tool = TOOL_FILL, .pen = 4, .name = "sea.png", .changed = true, .note = "Saved."};
    panel_status_text(&st, words);
    panel_position_text(&st, where);
    CHECK(strcmp(words, "32 x 16   Fill   sea.png (changed)   Saved.") == 0 && where[0] == '\0'); /* not over the picture: no place */
    st.tool = TOOL_PENCIL, st.changed = false, st.over = true, st.x = -3, st.y = INT32_MIN;
    panel_status_text(&st, words);
    panel_position_text(&st, where);
    CHECK(strncmp(words, "32 x 16   Pencil 1 px   sea.png   ", 34) == 0 && strcmp(where, "-3, -2147483648") == 0);
    memset(long_name, 'n', sizeof long_name - 1u), long_name[sizeof long_name - 1u] = '\0';
    memset(long_note, 'm', sizeof long_note - 1u), long_note[sizeof long_note - 1u] = '\0';
    st = (struct panel_status){.width = INT32_MAX, .height = INT32_MAX, .tool = TOOL_RECTANGLE, .pen = 4, .name = long_name, .changed = true, .note = long_note};
    memset(words, 'x', sizeof words);
    panel_status_text(&st, words); /* whatever it is given, it stays in its room */
    CHECK(strlen(words) < PANEL_STATUS && strstr(words, "Rectangle 16 px") != NULL);
}

int main(void) {
    RUN(test_the_layout);
    RUN(test_presses);
    RUN(test_the_tables);
    RUN(test_shortcuts);
    RUN(test_the_status_line);
    return check_failures != 0;
}
