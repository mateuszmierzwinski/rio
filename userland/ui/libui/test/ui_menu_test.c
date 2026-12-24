/* ui_menu: where its parts stand and what a pointer does to it. No font is
 * given, so every character is eight pixels wide. */
#include "ui_menu.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static struct ui_menu_item file_items[] = {{"New", 1, false}, {NULL, 0, false}, {"Quit", 2, false}};
static struct ui_menu_item view_items[] = {{"Bigger", 3, false}, {"Night", 4, true}};
static struct ui_menu_title titles[] = {{"File", file_items, 3}, {"View", view_items, 2}};
static struct ui_menu m;

static void fresh(void) {
    ui_menu_init(&m, NULL, 24, titles, 2);
}

/* A press and its release at (x, y); the press's result. */
static struct ui_menu_result click(int32_t x, int32_t y) {
    struct ui_menu_result r = ui_menu_pointer(&m, x, y, 1);
    (void)ui_menu_pointer(&m, x, y, 0);
    return r;
}

static void test_the_bar_is_laid_out_by_its_words(void) {
    struct canvas_rect file, view, list;
    fresh();
    file = ui_menu_title_rect(&m, 0), view = ui_menu_title_rect(&m, 1);
    CHECK(file.x == 8 && file.w == 4 * 8 + 20 && file.y == 24 && file.h == UI_MENU_HEIGHT);
    CHECK(view.x == file.x + file.w);
    list = ui_menu_list_rect(&m, 0);
    CHECK(list.x == file.x && list.y == 24 + UI_MENU_HEIGHT && list.h == 12 + 24 + 9 + 24);
    CHECK(ui_menu_title_rect(&m, 9).w == 0);
}

static void test_a_press_on_a_title_opens_and_shuts(void) {
    struct ui_menu_result r;
    fresh();
    r = click(20, 30);
    CHECK(r.taken && r.changed && r.chosen == 0 && m.open == 0 && ui_menu_is_open(&m));
    r = click(20, 30);
    CHECK(r.taken && r.changed && !ui_menu_is_open(&m));
}

static void test_events_elsewhere_are_the_programs_while_shut(void) {
    struct ui_menu_result r;
    fresh();
    r = click(300, 200);
    CHECK(!r.taken && !r.changed && r.chosen == 0);
    r = ui_menu_pointer(&m, 20, 30, 0); /* over the bar, no press */
    CHECK(r.taken && !r.changed && !ui_menu_is_open(&m));
}

static void test_an_item_is_chosen(void) {
    struct ui_menu_result r;
    fresh();
    (void)click(20, 30);
    r = ui_menu_pointer(&m, 30, 24 + 24 + 6 + 5, 0); /* over "New" */
    CHECK(r.taken && r.changed && m.hot == 0);
    r = ui_menu_pointer(&m, 31, 24 + 24 + 6 + 6, 0);
    CHECK(r.taken && !r.changed);
    r = click(30, 24 + 24 + 6 + 24 + 9 + 5); /* "Quit" */
    CHECK(r.taken && r.changed && r.chosen == 2 && !ui_menu_is_open(&m));
}

static void test_a_line_cannot_be_chosen(void) {
    struct ui_menu_result r;
    fresh();
    (void)click(20, 30);
    r = ui_menu_pointer(&m, 30, 24 + 24 + 6 + 24 + 4, 0);
    CHECK(m.hot == UI_MENU_NONE);
    r = click(30, 24 + 24 + 6 + 24 + 4);
    CHECK(r.taken && r.chosen == 0 && !ui_menu_is_open(&m));
}

static void test_a_press_outside_shuts_and_is_swallowed(void) {
    struct ui_menu_result r;
    fresh();
    (void)click(20, 30);
    r = click(400, 300);
    CHECK(r.taken && r.changed && r.chosen == 0 && !ui_menu_is_open(&m));
}

static void test_moving_to_another_title_opens_it(void) {
    struct ui_menu_result r;
    struct canvas_rect view;
    fresh();
    view = ui_menu_title_rect(&m, 1);
    (void)click(20, 30);
    r = ui_menu_pointer(&m, view.x + 5, 30, 0);
    CHECK(r.taken && r.changed && m.open == 1 && m.hot == UI_MENU_NONE);
    r = click(view.x + 30, 24 + 24 + 6 + 24 + 5); /* "Night" */
    CHECK(r.chosen == 4);
}

static void test_a_held_button_is_one_press(void) {
    fresh();
    (void)ui_menu_pointer(&m, 20, 30, 1);
    (void)ui_menu_pointer(&m, 21, 30, 1); /* still down: no second press */
    CHECK(ui_menu_is_open(&m));
}

static void test_it_draws_inside_the_canvas(void) {
    static uint32_t px[64 * 40 + 2];
    struct canvas c = {px + 1, 64, 40, 64}; /* smaller than the list: nothing may land outside */
    fresh();
    px[0] = px[64 * 40 + 1] = 0xdeadbeefu;
    (void)click(20, 30);
    (void)ui_menu_pointer(&m, 30, 24 + 24 + 6 + 5, 0);
    ui_menu_draw(&m, &c);
    CHECK(px[0] == 0xdeadbeefu && px[64 * 40 + 1] == 0xdeadbeefu);
}

int main(void) {
    test_the_bar_is_laid_out_by_its_words();
    test_a_press_on_a_title_opens_and_shuts();
    test_events_elsewhere_are_the_programs_while_shut();
    test_an_item_is_chosen();
    test_a_line_cannot_be_chosen();
    test_a_press_outside_shuts_and_is_swallowed();
    test_moving_to_another_title_opens_it();
    test_a_held_button_is_one_press();
    test_it_draws_inside_the_canvas();
    printf("%s\n", failures == 0 ? "ui_menu: all ok" : "ui_menu: FAILED");
    return failures == 0 ? 0 : 1;
}
