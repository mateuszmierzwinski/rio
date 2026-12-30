/* app: the tutor driven by keys, presses, menu items and the clock, with no window. */
#include "app.h"

#include <string.h>

#include "check.h"
#include "keys.h"

static struct progress progress;
static struct app app;
static int64_t now;

static void start(uint32_t passed) {
    progress_init(&progress);
    for (uint32_t i = 0; i < passed; i++) {
        progress_keep_lesson(progress_current(&progress), i, 1, 20);
    }
    app_init(&app, &progress, 3);
    (void)app_take_unsaved(&app);
    now = 1000;
}

static void type_text(const char *text) {
    for (size_t i = 0; text[i] != '\0'; i++) {
        now += 200;
        (void)app_key(&app, (uint32_t)text[i], now);
    }
}

/* The text that shows typed to its end without a slip. */
static void type_it_out(void) {
    char text[DRILL_TEXT_MAX];
    memcpy(text, app.drill.text, sizeof text);
    type_text(text + app.drill.at);
}

static void test_the_start(void) {
    start(0);
    CHECK(app.screen == APP_LESSONS && app.lesson == 0 && progress.learners == 1);
    CHECK(strcmp(app_learner(&app)->name, LEARNER_DEFAULT) == 0 && app_reached(&app) == 0);
    start(5);
    CHECK(app.lesson == 5 && app_reached(&app) == 4);
    (void)progress_use(&progress, "Ada");
    app_init(&app, &progress, 3);
    CHECK(app.screen == APP_LEARNER); /* several learners: who is it? */
}

static void test_a_lesson_from_list_to_result(void) {
    start(0);
    CHECK(app_key(&app, KEY_RETURN, now) && app.screen == APP_EXPLAIN && app_buttons(&app).count == 1);
    CHECK(app_key(&app, KEY_RETURN, now) && app.screen == APP_DRILL && app.part == 0 && app.lines >= 1);
    CHECK(strcmp(app.drill.text, course_lesson(0)->drill[0].text) == 0);
    type_it_out();
    CHECK(app.screen == APP_DRILL && app.part == 1);
    type_it_out();
    type_it_out();
    CHECK(app.screen == APP_RESULT && app.result.passed && app.result.accuracy == 100 && app.result.stars == 3);
    CHECK(app.result.wpm >= 60 && app.result.wpm <= 66 && app.result.missed[0] == '\0' && confetti_flies(&app.confetti));
    CHECK(app_learner(&app)->stars[0] == 3 && app_learner(&app)->best_wpm[0] == app.result.wpm && app_learner(&app)->hits['f'] > 10);
    CHECK(app_take_unsaved(&app) && !app_take_unsaved(&app));
    CHECK(strcmp(app_buttons(&app).label[0], "Next") == 0 && app_key(&app, KEY_RETURN, now));
    CHECK(app.screen == APP_EXPLAIN && app.lesson == 1);
}

static void test_a_lesson_not_passed(void) {
    start(0);
    (void)app_key(&app, KEY_RETURN, now);
    (void)app_key(&app, KEY_RETURN, now);
    while (app.screen == APP_DRILL) {
        type_text("kkkk");
        type_it_out();
    }
    CHECK(app.screen == APP_RESULT && !app.result.passed && app.result.stars == 0 && app.result.accuracy < 94);
    CHECK(app.result.missed[0] != '\0' && !confetti_flies(&app.confetti) && app_learner(&app)->stars[0] == 0);
    CHECK(app_buttons(&app).count == 2 && strcmp(app_buttons(&app).label[0], "Again") == 0);
    CHECK(app_learner(&app)->misses[(uint32_t)app.result.missed[0]] >= 4);
    CHECK(app_key(&app, KEY_RETURN, now) && app.screen == APP_EXPLAIN && app.lesson == 0);
}

static void test_a_locked_lesson_does_not_open(void) {
    struct canvas_rect third = layout_lesson_card(2), first = layout_lesson_card(0);
    start(0);
    CHECK(app_key(&app, KEY_RIGHT, now) && app.lesson == 1 && !app_key(&app, KEY_RETURN, now) && app.screen == APP_LESSONS);
    CHECK(!app_press(&app, third.x + 4, third.y + 4, now) && app.screen == APP_LESSONS);
    CHECK(!app_press(&app, 3, LAYOUT_H - 3, now));
    CHECK(app_press(&app, first.x + 4, first.y + 4, now) && app.screen == APP_EXPLAIN && app.lesson == 0);
}

static void test_the_mark_stays_in_the_list(void) {
    start(0);
    CHECK(!app_key(&app, KEY_LEFT, now) && !app_key(&app, KEY_UP, now) && app.lesson == 0);
    CHECK(app_key(&app, KEY_DOWN, now) && app.lesson == LAYOUT_LESSON_COLUMNS && !app_key(&app, 'x', now));
    app.lesson = COURSE_LESSONS - 1u;
    CHECK(!app_key(&app, KEY_RIGHT, now) && !app_key(&app, KEY_DOWN, now) && app.lesson == COURSE_LESSONS - 1u);
}

static void test_a_wrong_key_flashes_and_fades(void) {
    start(0);
    (void)app_key(&app, KEY_RETURN, now);
    (void)app_key(&app, KEY_RETURN, now);
    CHECK(app_key(&app, 'x', now) && app_flashes(&app, now + 1) && app.drill.at == 0 && app.tally.misses == 1);
    CHECK(app_wait_ms(&app, now + 100) == APP_FLASH_MS - 100);
    CHECK(app_tick(&app, now + APP_FLASH_MS) && !app_flashes(&app, now + APP_FLASH_MS));
    CHECK(app_key(&app, 'x', now) && app_key(&app, 'f', now + 50) && !app_flashes(&app, now + 51)); /* the right key clears it */
}

static void test_keys_the_tutor_does_not_take(void) {
    start(0);
    (void)app_key(&app, KEY_RETURN, now);
    (void)app_key(&app, KEY_RETURN, now);
    CHECK(!app_key(&app, KEY_RETURN, now) && !app_key(&app, KEY_BACKSPACE, now) && !app_key(&app, 0xffe1u, now));
    CHECK(!app_key(&app, KEY_LEFT, now) && app.tally.misses == 0 && app.tally.hits == 0 && !app.drill.running);
}

static void test_pausing_and_leaving(void) {
    start(0);
    (void)app_key(&app, KEY_RETURN, now);
    (void)app_key(&app, KEY_RETURN, now);
    type_text("ff");
    CHECK(app_key(&app, KEY_ESCAPE, now + 300) && app.paused && app.tally.ms == 500);
    CHECK(!app_key(&app, 'f', now + 400) && app.drill.at == 2); /* nothing is typed while paused */
    CHECK(app_clock_ms(&app, now + 60000) == 500 && !app_tick(&app, now + 60000));
    CHECK(app_key(&app, KEY_RETURN, now + 90000) && !app.paused);
    now += 90000;
    type_text("f");
    CHECK(app.tally.ms == 700); /* the pause is not typing time */
    CHECK(app_key(&app, KEY_ESCAPE, now) && app_key(&app, KEY_ESCAPE, now) && app.screen == APP_LESSONS);
    CHECK(app_learner(&app)->hits['f'] == 3 && app_learner(&app)->stars[0] == 0 && app_take_unsaved(&app));
}

static void test_free_practice(void) {
    start(6);
    app_item(&app, APP_ITEM_PRACTICE);
    CHECK(app.screen == APP_CHOICE && app.mode == APP_PRACTICE && app_buttons(&app).count == 3);
    CHECK(!app_key(&app, KEY_LEFT, now) && app_key(&app, KEY_RIGHT, now) && app.choice == 1 && app_key(&app, KEY_RETURN, now));
    CHECK(app.screen == APP_DRILL && app.drill.length <= APP_TEXT_CHUNK && app.left >= 300 - APP_TEXT_CHUNK);
    for (uint32_t texts = 0; texts < 8 && app.screen == APP_DRILL; texts++) {
        struct keyset keys = course_keys(5);
        CHECK(keyset_covers(&keys, app.drill.text));
        type_it_out();
    }
    CHECK(app.screen == APP_RESULT && app.result.passed && app.result.stars == 0 && app.tally.hits > 200 && app.tally.hits <= 300);
    CHECK(app_buttons(&app).count == 2 && app_key(&app, KEY_RETURN, now) && app.screen == APP_DRILL); /* again */
}

static void test_a_speed_test_ends_with_its_time(void) {
    start(17);
    app_item(&app, APP_ITEM_TEST);
    CHECK(app.mode == APP_TEST && app_buttons(&app).count == 2 && app_key(&app, KEY_RETURN, now) && app.limit_ms == 60000);
    CHECK(app_clock_ms(&app, now) == 60000 && !app_tick(&app, now + 999999)); /* the clock waits for the first key */
    for (uint32_t i = 0; i < 200; i++) {
        char wanted[2] = {drill_wanted(&app.drill), '\0'};
        type_text(wanted);
        (void)app_tick(&app, now);
    }
    CHECK(app.screen == APP_DRILL && app_clock_ms(&app, now) == 60000 - 199 * 200 && app_wait_ms(&app, now) <= 500);
    for (uint32_t i = 0; i < 200 && app.screen == APP_DRILL; i++) { /* on through a second text until the minute is up */
        char wanted[2] = {drill_wanted(&app.drill), '\0'};
        type_text(wanted);
        (void)app_tick(&app, now);
    }
    CHECK(app.screen == APP_RESULT && app.result.ms == 60000 && app.result.wpm >= 59 && app.result.wpm <= 61);
    CHECK(app.result.best && app_learner(&app)->test_wpm[0] == app.result.wpm && confetti_flies(&app.confetti));
}

static void test_the_learner_screen(void) {
    struct canvas_rect row;
    start(3);
    app_item(&app, APP_ITEM_LEARNER);
    CHECK(app.screen == APP_LEARNER && !app_key(&app, KEY_RETURN, now) && !app_key(&app, '/', now) && !app_key(&app, '.', now));
    CHECK(app_key(&app, 'A', now) && app_key(&app, 'd', now) && app_key(&app, 'x', now) && app_key(&app, KEY_BACKSPACE, now));
    CHECK(app_key(&app, 'a', now) && app_key(&app, KEY_RETURN, now) && app.screen == APP_LESSONS);
    CHECK(strcmp(app_learner(&app)->name, "Ada") == 0 && progress.learners == 2 && app.lesson == 0 && app_take_unsaved(&app));
    app_item(&app, APP_ITEM_LEARNER);
    row = layout_learner_row(0);
    CHECK(!app_press(&app, 5, 5, now) && app_press(&app, row.x + 3, row.y + 3, now) && app.lesson == 3);
    CHECK(strcmp(app_learner(&app)->name, LEARNER_DEFAULT) == 0);
    app_item(&app, APP_ITEM_LEARNER);
    CHECK(app_key(&app, 'Z', now) && app_key(&app, KEY_ESCAPE, now) && app.screen == APP_LESSONS && progress.learners == 2);
}

static void test_the_menu(void) {
    start(0);
    app_item(&app, APP_ITEM_AID);
    CHECK(progress.aid_hidden && app_take_unsaved(&app));
    app_item(&app, APP_ITEM_AID);
    CHECK(!progress.aid_hidden);
    (void)app_key(&app, KEY_RETURN, now);
    (void)app_key(&app, KEY_RETURN, now);
    type_text("f");
    app_item(&app, APP_ITEM_LESSONS); /* out of a drill by the menu: the key struck still counts */
    CHECK(app.screen == APP_LESSONS && app_learner(&app)->hits['f'] == 1);
    app_item(&app, APP_ITEM_CLOSE);
    CHECK(app.closing);
}

static void test_the_clock_at_rest(void) {
    start(0);
    CHECK(!app_tick(&app, now) && app_wait_ms(&app, now) >= 1000 && app_buttons(&app).count == 0);
    CHECK(!app_press(&app, 500, 400, now) && !app_flashes(&app, now));
}

int main(void) {
    RUN(test_the_start);
    RUN(test_a_lesson_from_list_to_result);
    RUN(test_a_lesson_not_passed);
    RUN(test_a_locked_lesson_does_not_open);
    RUN(test_the_mark_stays_in_the_list);
    RUN(test_a_wrong_key_flashes_and_fades);
    RUN(test_keys_the_tutor_does_not_take);
    RUN(test_pausing_and_leaving);
    RUN(test_free_practice);
    RUN(test_a_speed_test_ends_with_its_time);
    RUN(test_the_learner_screen);
    RUN(test_the_menu);
    RUN(test_the_clock_at_rest);
    return check_failures != 0;
}
