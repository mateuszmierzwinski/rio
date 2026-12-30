/* layout: a text cut into lines, the line shown, and where things stand and are hit. */
#include "layout.h"

#include <string.h>

#include "check.h"

static void test_wrapping_at_spaces(void) {
    const char *text = "aaa bbb ccc dd";
    struct layout_line line[8];
    uint32_t lines = layout_wrap(text, (uint32_t)strlen(text), 8, line, 8);
    CHECK(lines == 2 && line[0].start == 0 && line[0].length == 8 && line[1].start == 8 && line[1].length == 6);
    CHECK(layout_line_of(line, lines, 0) == 0 && layout_line_of(line, lines, 7) == 0 && layout_line_of(line, lines, 8) == 1);
    CHECK(layout_line_of(line, lines, 99) == 1);
}

static void test_wrapping_what_does_not_fit(void) {
    struct layout_line line[4];
    CHECK(layout_wrap("abcdefghij", 10, 4, line, 4) == 3 && line[0].length == 4 && line[2].length == 2); /* a long word is cut */
    CHECK(layout_wrap("abcdefghij", 10, 4, line, 2) == 2); /* no more lines than there is room for */
    CHECK(layout_wrap("abc", 3, 0, line, 4) == 0 && layout_wrap("", 0, 10, line, 4) == 0 && layout_wrap("abc", 3, 10, line, 0) == 0);
    CHECK(layout_line_of(line, 0, 5) == 0);
}

static void test_every_character_is_in_one_line(void) {
    const char *text = "the quiet writer has pretty good posture; they sit up straight for hours and hours";
    struct layout_line line[LAYOUT_LINES_MAX];
    uint32_t length = (uint32_t)strlen(text), lines = layout_wrap(text, length, 20, line, LAYOUT_LINES_MAX), next = 0;
    for (uint32_t i = 0; i < lines; i++) {
        CHECK(line[i].start == next && line[i].length >= 1 && line[i].length <= 20);
        next += line[i].length;
    }
    CHECK(next == length);
}

static void test_the_first_line_shown(void) {
    CHECK(layout_first_shown(2, 1, 3) == 0 && layout_first_shown(10, 0, 3) == 0 && layout_first_shown(10, 1, 3) == 0);
    CHECK(layout_first_shown(10, 5, 3) == 4 && layout_first_shown(10, 9, 3) == 7 && layout_first_shown(0, 0, 3) == 0);
}

static void test_lesson_cards(void) {
    struct canvas_rect first = layout_lesson_card(0), last = layout_lesson_card(27);
    CHECK(first.x >= 0 && first.y >= LAYOUT_TOP && last.x + last.w <= LAYOUT_W && last.y + last.h <= LAYOUT_H);
    CHECK(layout_lesson_at(28, first.x + 5, first.y + 5) == 0 && layout_lesson_at(28, last.x + 5, last.y + 5) == 27);
    CHECK(layout_lesson_at(28, 2, 2) == LAYOUT_NONE && layout_lesson_at(28, -50, 100000) == LAYOUT_NONE);
    CHECK(layout_lesson_at(0, first.x + 5, first.y + 5) == LAYOUT_NONE);
}

static void test_buttons_and_learner_rows(void) {
    struct canvas_rect one = layout_button(0, 3, 400), three = layout_button(2, 3, 400), row = layout_learner_row(1);
    CHECK(one.x + one.w < three.x && three.x + three.w <= LAYOUT_W && one.x >= 0);
    CHECK(layout_button_at(3, 400, one.x + 1, 401) == 0 && layout_button_at(3, 400, three.x + 1, 401) == 2);
    CHECK(layout_button_at(3, 400, one.x - 1, 401) == LAYOUT_NONE && layout_button_at(0, 400, one.x + 1, 401) == LAYOUT_NONE);
    CHECK(layout_learner_at(2, row.x + 1, row.y + 1) == 1 && layout_learner_at(1, row.x + 1, row.y + 1) == LAYOUT_NONE);
}

static void test_the_drill_screen_fits_the_window(void) {
    struct canvas_rect panel = layout_text_panel(), board = layout_board(), left = layout_hand(true), right = layout_hand(false);
    struct canvas_rect last = layout_text_cell(LAYOUT_TEXT_COLUMNS - 1u, LAYOUT_TEXT_LINES - 1u), figure = layout_figure(0);
    CHECK(last.x + last.w <= panel.x + panel.w && last.y + last.h <= panel.y + panel.h && layout_text_cell(0, 0).x >= panel.x);
    CHECK(panel.y + panel.h <= board.y && board.y + board.h <= LAYOUT_H && left.x >= 0 && right.x + right.w <= LAYOUT_W);
    CHECK(left.x + left.w <= board.x + 12 && board.x + board.w <= right.x + 12);
    CHECK(figure.y >= LAYOUT_TOP && layout_figure(LAYOUT_FIGURES - 1u).x + figure.w <= LAYOUT_W && figure.y + figure.h <= panel.y);
}

int main(void) {
    RUN(test_wrapping_at_spaces);
    RUN(test_wrapping_what_does_not_fit);
    RUN(test_every_character_is_in_one_line);
    RUN(test_the_first_line_shown);
    RUN(test_lesson_cards);
    RUN(test_buttons_and_learner_rows);
    RUN(test_the_drill_screen_fits_the_window);
    return check_failures != 0;
}
