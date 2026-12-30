/* menus: every item is a command the app carries out, and the marks follow the app. */
#include "menus.h"

#include <string.h>

#include "check.h"

static struct app app;
static struct ui_menu menu;
static uint64_t now;

static uint64_t clock_ms(void) {
    return ++now;
}

static const struct ui_menu_item *item_of(uint32_t id) {
    for (uint32_t t = 0; t < menu.titles; t++) {
        for (uint32_t i = 0; i < menu.title[t].items; i++) {
            if (menu.title[t].item[i].id == id) {
                return &menu.title[t].item[i];
            }
        }
    }
    return NULL;
}

static void test_the_bar(void) {
    menus_begin(&menu, NULL, 24);
    CHECK(menu.titles == MENUS_TITLES && menu.top == 24 && strcmp(menu.title[0].label, "File") == 0);
    CHECK(strcmp(menu.title[2].label, "Lessons") == 0 && strcmp(menu.title[4].label, "Help") == 0);
}

static void test_every_item_is_a_command(void) {
    uint32_t seen = 0;
    menus_begin(&menu, NULL, 24);
    for (uint32_t t = 0; t < menu.titles; t++) {
        for (uint32_t i = 0; i < menu.title[t].items; i++) {
            const struct ui_menu_item *item = &menu.title[t].item[i];
            CHECK((item->label == NULL) == (item->id == 0)); /* a line between groups has no command */
            CHECK(item->id < DO_COMMANDS);
            seen += item->id != 0 ? 1u : 0u;
        }
    }
    CHECK(seen == DO_COMMANDS - 1u); /* every command of the app has its item, once */
    for (uint32_t id = DO_NOTHING + 1u; id < DO_COMMANDS; id++) {
        CHECK(item_of(id) != NULL);
    }
}

static void test_the_marks_follow_the_app(void) {
    CHECK(app_begin(&app, NULL, clock_ms));
    menus_begin(&menu, NULL, 24);
    menus_mark(&app);
    CHECK(item_of(DO_SPEED + SPEED_SLOW)->checked && !item_of(DO_SPEED + SPEED_FAST)->checked);
    CHECK(item_of(DO_STYLE_CLASSIC)->checked && !item_of(DO_STYLE_C)->checked && !item_of(DO_GRID)->checked);
    (void)app_command(&app, DO_SPEED + SPEED_AT_ONCE), (void)app_command(&app, DO_STYLE_C);
    (void)app_command(&app, DO_GRID), (void)app_command(&app, DO_COORDINATES);
    menus_mark(&app);
    CHECK(item_of(DO_SPEED + SPEED_AT_ONCE)->checked && !item_of(DO_SPEED + SPEED_SLOW)->checked);
    CHECK(item_of(DO_STYLE_C)->checked && !item_of(DO_STYLE_CLASSIC)->checked && item_of(DO_GRID)->checked && item_of(DO_COORDINATES)->checked);
    CHECK(!item_of(DO_RUN)->checked && !item_of(DO_SAVE)->checked);
    (void)app_command(&app, DO_GRID);
    menus_mark(&app);
    CHECK(!item_of(DO_GRID)->checked);
    CHECK(app_command(&app, DO_COMMANDS) == ASK_NOTHING && app_command(&app, (enum app_command)9999) == ASK_NOTHING); /* no such command: nothing */
    app_end(&app);
}

int main(void) {
    RUN(test_the_bar);
    RUN(test_every_item_is_a_command);
    RUN(test_the_marks_follow_the_app);
    return check_failures != 0;
}
