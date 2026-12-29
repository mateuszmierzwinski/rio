/* ui_popup: where its lists stand and what a pointer does to them. No font
 * is given, so every character is eight pixels wide. */
#include "ui_popup.h"

#include <stdio.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static const struct ui_popup_item kinds[] = {{"Text file", 21, false, NULL, 0}};
static const struct ui_popup_item items[] = {{"Open", 1, false, NULL, 0},
                                             {NULL, 0, false, NULL, 0},
                                             {"New file", 0, false, kinds, 1},
                                             {"Paste", 3, true, NULL, 0},
                                             {"Details", 4, false, NULL, 0}};
static const struct canvas_rect window = {0, 24, 600, 400};
static struct ui_popup p;

static struct ui_popup_result move(int32_t x, int32_t y) {
    return ui_popup_pointer(&p, x, y, 0);
}

static struct ui_popup_result click(int32_t x, int32_t y) {
    struct ui_popup_result r;
    (void)ui_popup_pointer(&p, x, y, 0);
    r = ui_popup_pointer(&p, x, y, 1);
    (void)ui_popup_pointer(&p, x, y, 0);
    return r;
}

static void test_it_opens_where_the_press_was_and_stays_in_the_window(void) {
    struct canvas_rect r;
    ui_popup_open(&p, NULL, items, 5, window, 100, 100);
    r = ui_popup_rect(&p);
    CHECK(p.open && r.x == 100 && r.y == 100 && r.w == 150 && r.h == 12 + 4 * UI_POPUP_ROW + 9);
    ui_popup_open(&p, NULL, items, 5, window, 590, 395);
    r = ui_popup_rect(&p);
    CHECK(r.x + r.w == 600 && r.y + r.h == 400);
    ui_popup_open(&p, NULL, items, 5, window, 10, 2); /* above the content: moved under the title */
    CHECK(ui_popup_rect(&p).y == 24);
    ui_popup_open(&p, NULL, items, 0, window, 10, 10);
    CHECK(!p.open);
}

static void test_a_press_on_a_row_chooses_it(void) {
    struct ui_popup_result r;
    ui_popup_open(&p, NULL, items, 5, window, 100, 100);
    (void)ui_popup_pointer(&p, 100, 100, 0); /* the opening button comes up */
    r = move(120, 115);
    CHECK(r.taken && r.changed && p.hot == 0);
    CHECK(!move(121, 116).changed); /* the same row: nothing to draw */
    r = click(120, 115);
    CHECK(r.chosen == 1 && r.changed && !p.open);
    CHECK(!ui_popup_pointer(&p, 120, 115, 0).taken); /* shut: events are the program's again */
}

static void test_what_cannot_be_chosen_is_not(void) {
    ui_popup_open(&p, NULL, items, 5, window, 100, 100);
    (void)ui_popup_pointer(&p, 100, 100, 0);
    CHECK(click(120, 106 + 28 + 9 + 28 + 10).chosen == 0 && p.open); /* Paste, disabled */
    CHECK(click(120, 106 + 28 + 4).chosen == 0 && p.open);           /* the line */
    CHECK(click(400, 300).chosen == 0 && !p.open);                   /* elsewhere: it shuts */
}

static void test_a_row_opens_its_list_beside_it(void) {
    struct canvas_rect sub;
    struct ui_popup_result r;
    ui_popup_open(&p, NULL, items, 5, window, 100, 100);
    (void)ui_popup_pointer(&p, 100, 100, 0);
    CHECK(ui_popup_sub_rect(&p).w == 0);
    r = move(120, 106 + 28 + 9 + 10); /* New file */
    sub = ui_popup_sub_rect(&p);
    CHECK(r.changed && p.sub_of == 2 && sub.w != 0 && sub.x == 100 + 150 - 4);
    CHECK(click(120, 106 + 28 + 9 + 10).chosen == 0 && p.open); /* a press on it keeps both open */
    (void)move(sub.x + 20, sub.y + 16);
    CHECK(p.sub_hot == 0 && p.sub_of == 2);
    CHECK(click(sub.x + 20, sub.y + 16).chosen == 21 && !p.open);
    ui_popup_open(&p, NULL, items, 5, window, 440, 100); /* no room to the right: to the left */
    (void)ui_popup_pointer(&p, 440, 100, 0);
    (void)move(460, 106 + 28 + 9 + 10);
    CHECK(ui_popup_sub_rect(&p).x + ui_popup_sub_rect(&p).w <= ui_popup_rect(&p).x + 4);
    (void)move(460, 110); /* onto a plain row: the second list goes */
    CHECK(p.sub_of == UI_POPUP_NONE);
}

int main(void) {
    test_it_opens_where_the_press_was_and_stays_in_the_window();
    test_a_press_on_a_row_chooses_it();
    test_what_cannot_be_chosen_is_not();
    test_a_row_opens_its_list_beside_it();
    if (failures == 0) {
        printf("ui_popup_test: every check passed\n");
    }
    return failures == 0 ? 0 : 1;
}
