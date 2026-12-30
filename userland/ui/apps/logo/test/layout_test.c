/* layout: every part stands inside the window, none over another, and a press finds the part it is on. */
#include "layout.h"

#include "check.h"

static bool inside_window(struct canvas_rect r) {
    return r.w > 0 && r.h > 0 && r.x >= 0 && r.y >= LAYOUT_TOP && r.x + r.w <= LAYOUT_W && r.y + r.h <= LAYOUT_H;
}

static bool overlap(struct canvas_rect a, struct canvas_rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static struct canvas_rect all[32];
static uint32_t count;

static void gather(void) {
    static const uint8_t counts[PARTS] = {[PART_FIELD] = 1, [PART_CLEAR] = 1, [PART_SPEED] = LAYOUT_SPEEDS, [PART_NEXT_STEP] = 1,
                                          [PART_CMDLINE] = 1, [PART_LOG] = 1, [PART_TUTOR_BUTTON] = LAYOUT_TUTOR_BUTTONS,
                                          [PART_STYLE] = LAYOUT_STYLES, [PART_RUN] = 1, [PART_STOP] = 1, [PART_EDITOR] = 1};
    count = 0;
    for (uint32_t part = 0; part < PARTS; part++) {
        for (uint32_t i = 0; i < counts[part]; i++) {
            all[count++] = layout_box((enum layout_part)part, i);
        }
    }
}

static void test_parts_fit_and_do_not_overlap(void) {
    gather();
    CHECK(count == 19);
    for (uint32_t i = 0; i < count; i++) {
        CHECK(inside_window(all[i]));
        for (uint32_t j = i + 1u; j < count; j++) {
            CHECK(!overlap(all[i], all[j]));
        }
    }
}

static void test_a_press_finds_its_part(void) {
    struct canvas_rect fast = layout_box(PART_SPEED, 2), check = layout_box(PART_TUTOR_BUTTON, 2);
    struct layout_hit hit = layout_at(fast.x + 3, fast.y + 3);
    CHECK(hit.part == PART_SPEED && hit.index == 2);
    hit = layout_at(check.x + check.w - 1, check.y + check.h - 1);
    CHECK(hit.part == PART_TUTOR_BUTTON && hit.index == 2);
    CHECK(layout_at(320, 200).part == PART_FIELD && layout_at(700, 500).part == PART_EDITOR);
    CHECK(layout_at(0, 0).part == PART_NONE && layout_at(-5, 100).part == PART_NONE && layout_at(5000, 5000).part == PART_NONE);
}

static void test_no_such_part(void) {
    CHECK(layout_box(PART_SPEED, LAYOUT_SPEEDS).w == 0 && layout_box(PART_RUN, 1).w == 0 && layout_box(PARTS, 0).w == 0);
    CHECK(layout_box(PART_NONE, 0).w == 0 && layout_box(PART_TUTOR_BUTTON, 99).w == 0);
}

static void test_the_tutor_panel_holds_its_parts(void) {
    struct canvas_rect panel = layout_tutor(), bubble = layout_bubble(), portrait = layout_portrait();
    CHECK(inside_window(panel) && !overlap(bubble, portrait));
    CHECK(bubble.x >= panel.x && bubble.x + bubble.w <= panel.x + panel.w && portrait.y + portrait.h <= panel.y + panel.h);
    CHECK((uint32_t)(bubble.h - 12) / LAYOUT_BUBBLE_ROW == LAYOUT_BUBBLE_ROWS);
    for (uint32_t i = 0; i < LAYOUT_TUTOR_BUTTONS; i++) {
        CHECK(!overlap(layout_box(PART_TUTOR_BUTTON, i), bubble));
    }
}

static void test_cards(void) {
    struct canvas_rect large = layout_card(true), small = layout_card(false);
    struct canvas_rect last = layout_card_part(true, PART_CARD_LESSON, LAYOUT_CARD_LESSONS - 1u);
    struct layout_hit hit;
    CHECK(inside_window(large) && inside_window(small));
    CHECK(last.x + last.w <= large.x + large.w && last.y + last.h <= large.y + large.h);
    hit = layout_card_at(true, 21, last.x + 5, last.y + 5);
    CHECK(hit.part == PART_CARD); /* row 24 of a course of 21: nothing there */
    hit = layout_card_at(true, 21, layout_card_part(true, PART_CARD_LESSON, 20).x + 5, layout_card_part(true, PART_CARD_LESSON, 20).y + 5);
    CHECK(hit.part == PART_CARD_LESSON && hit.index == 20);
    CHECK(layout_card_at(true, 21, 2, LAYOUT_TOP + 2).part == PART_NONE);
    hit = layout_card_at(false, 0, layout_card_part(false, PART_CARD_ANSWER, 1).x + 2, layout_card_part(false, PART_CARD_ANSWER, 1).y + 2);
    CHECK(hit.part == PART_CARD_ANSWER && hit.index == 1);
    CHECK(layout_card_part(false, PART_CARD_CLOSE, 0).w == 0 && layout_card_part(true, PART_CARD_ANSWER, 0).w == 0);
}

static void test_editor_cells(void) {
    struct canvas_rect box = layout_box(PART_EDITOR, 0);
    uint32_t row, column;
    layout_editor_cell(box.x + LAYOUT_GUTTER + 4, box.y + 7, &row, &column);
    CHECK(row == 0 && column == 0);
    layout_editor_cell(box.x + LAYOUT_GUTTER + 4 + 5 * LAYOUT_EDITOR_PITCH + 1, box.y + 6 + 3 * LAYOUT_ROW + 2, &row, &column);
    CHECK(row == 3 && column == 5);
    layout_editor_cell(-100, -100, &row, &column);
    CHECK(row == 0 && column == 0);
}

int main(void) {
    RUN(test_parts_fit_and_do_not_overlap);
    RUN(test_a_press_finds_its_part);
    RUN(test_no_such_part);
    RUN(test_the_tutor_panel_holds_its_parts);
    RUN(test_cards);
    RUN(test_editor_cells);
    return check_failures != 0;
}
