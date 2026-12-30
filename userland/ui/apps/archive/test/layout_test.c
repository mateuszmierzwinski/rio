#include "check.h"
#include "layout.h"

static void test_sizes(void) {
    struct layout l = layout_of(900, 600), least = layout_of(10, -5);
    CHECK(l.w == 900 && l.h == 600);
    CHECK(least.w == LAYOUT_W_MIN && least.h == LAYOUT_H_MIN);
}

static bool overlap(struct canvas_rect a, struct canvas_rect b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static void test_nothing_lies_over_anything(void) {
    const struct layout sizes[] = {layout_of(LAYOUT_W, LAYOUT_H), layout_of(LAYOUT_W_MIN, LAYOUT_H_MIN), layout_of(1280, 696)};
    for (int s = 0; s < 3; s++) {
        const struct layout *l = &sizes[s];
        struct canvas_rect path = layout_path(l), titles = layout_titles(l), list = layout_list(l), foot = layout_foot(l);
        CHECK(layout_button(l, BUTTON_OPEN).y >= LAYOUT_TOP + LAYOUT_MENU);
        CHECK(!overlap(layout_button(l, BUTTON_OPEN), layout_button(l, BUTTON_EXTRACT_ALL)));
        CHECK(!overlap(layout_button(l, BUTTON_EXTRACT_ALL), layout_button(l, BUTTON_EXTRACT_SELECTED)));
        CHECK(!overlap(layout_button(l, BUTTON_EXTRACT_SELECTED), path) && !overlap(path, titles) && !overlap(titles, list));
        CHECK(!overlap(list, foot) && foot.y + foot.h <= l->h && list.h >= LAYOUT_ROW);
        CHECK(layout_button(l, BUTTON_EXTRACT_SELECTED).x + layout_button(l, BUTTON_EXTRACT_SELECTED).w <= l->w);
        for (int c = 0; c + 1 < LAYOUT_COLUMNS; c++) {
            struct canvas_rect a = layout_column(l, (enum layout_column)c), b = layout_column(l, (enum layout_column)(c + 1));
            CHECK(a.x + a.w == b.x && a.w > 0);
        }
    }
}

static void test_what_is_at_a_point(void) {
    const struct layout l = layout_of(LAYOUT_W, LAYOUT_H);
    struct canvas_rect all = layout_button(&l, BUTTON_EXTRACT_ALL), size = layout_column(&l, COLUMN_SIZE), list = layout_list(&l);
    CHECK(layout_button_at(&l, all.x + 3, all.y + 3) == BUTTON_EXTRACT_ALL);
    CHECK(layout_button_at(&l, all.x - 5, all.y + 3) == -1 && layout_button_at(&l, 5, 5) == -1);
    CHECK(layout_column_at(&l, size.x + 1, size.y + 1) == COLUMN_SIZE && layout_column_at(&l, 20, size.y + 1) == COLUMN_NAME);
    CHECK(layout_column_at(&l, size.x + 1, size.y - 2) == -1);
    CHECK(layout_row_at(&l, list.x + 5, list.y, 0) == 0);
    CHECK(layout_row_at(&l, list.x + 5, list.y + LAYOUT_ROW * 2 + 3, 10) == 12);
    CHECK(layout_row_at(&l, list.x + 5, list.y - 1, 0) == -1);
    CHECK(layout_row_at(&l, list.x + 5, list.y + layout_rows(&l) * LAYOUT_ROW, 0) == -1);
    CHECK(layout_row_at(&l, -40, list.y + 2, 0) == -1 && layout_row_at(&l, list.x + 5, list.y + 2, -3) == -1);
}

static void test_scrolling(void) {
    const struct layout l = layout_of(LAYOUT_W, LAYOUT_H);
    int32_t shown = layout_rows(&l);
    CHECK(shown > 5);
    CHECK(layout_scroll(&l, 100, 0) == 0 && layout_scroll(&l, 100, -7) == 0);
    CHECK(layout_scroll(&l, 100, 1000) == 100 - shown);
    CHECK(layout_scroll(&l, 3, 2) == 0 && layout_scroll(&l, 0, 5) == 0);
    CHECK(layout_scroll_to(&l, 100, 0, shown) == 1);
    CHECK(layout_scroll_to(&l, 100, 50, 20) == 20);
    CHECK(layout_scroll_to(&l, 100, 50, 55) == 50);
    CHECK(layout_scroll_to(&l, 100, 0, 99) == 100 - shown);
    CHECK(layout_scroll_to(&l, 2, 9, 1) == 0);
}

static void test_the_sheet(void) {
    const struct layout l = layout_of(LAYOUT_W, LAYOUT_H), small = {LAYOUT_SMALL_W, LAYOUT_SMALL_H};
    struct canvas_rect sheet = layout_sheet(&l, false), whole = layout_sheet(&small, true);
    struct canvas_rect right = layout_sheet_button(sheet, 0), left = layout_sheet_button(sheet, 1);
    CHECK(sheet.x >= 0 && sheet.y >= LAYOUT_TOP && sheet.x + sheet.w <= l.w && sheet.y + sheet.h <= l.h);
    CHECK(whole.x == 0 && whole.y == LAYOUT_TOP && whole.w == small.w && whole.y + whole.h == small.h);
    CHECK(whole.h >= LAYOUT_SHEET_LINES * LAYOUT_LINE + 60);
    CHECK(!overlap(right, left) && left.x >= sheet.x && right.x + right.w <= sheet.x + sheet.w);
    CHECK(right.y >= sheet.y + LAYOUT_SHEET_LINES * LAYOUT_LINE + 20 && right.y + right.h <= sheet.y + sheet.h);
    CHECK(layout_sheet_button_at(sheet, 2, right.x + 2, right.y + 2) == 0);
    CHECK(layout_sheet_button_at(sheet, 2, left.x + 2, left.y + 2) == 1);
    CHECK(layout_sheet_button_at(sheet, 1, left.x + 2, left.y + 2) == -1); /* one button: there is no second */
    CHECK(layout_sheet_button_at(sheet, 2, sheet.x + 2, sheet.y + 2) == -1);
    CHECK(layout_inside(sheet, sheet.x, sheet.y) && !layout_inside(sheet, sheet.x + sheet.w, sheet.y));
}

int main(void) {
    RUN(test_sizes);
    RUN(test_nothing_lies_over_anything);
    RUN(test_what_is_at_a_point);
    RUN(test_scrolling);
    RUN(test_the_sheet);
    return check_failures != 0;
}
