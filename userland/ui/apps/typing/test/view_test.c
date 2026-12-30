/* view: every screen drawn into a canvas in memory with the real fonts.
 * Checked here: each screen draws something, and nothing above the menu
 * bar. With a folder as the one argument each picture is also written
 * there as a PNG, to be looked at. */
#include "view.h"

#include <stdio.h>
#include <string.h>

#include "check.h"
#include "keys.h"
#include "look.h"
#include "png.h"

#define GLASS 0xffeef0f5u
#define NIGHT 0xff23283au

static uint32_t px[LAYOUT_W * LAYOUT_H];
static struct canvas picture = {px, LAYOUT_W, LAYOUT_H, LAYOUT_W};
static uint8_t words_ttf[1 << 20], text_ttf[1 << 20];
static struct canvas_font words_font, text_font;
static struct art_fonts fonts = {&words_font, &text_font};
static struct progress progress;
static struct app app;
static const char *folder;

static bool load(struct canvas_font *font, uint8_t *bytes, size_t room, const char *path) {
    FILE *f = fopen(path, "rb");
    size_t n = f != NULL ? fread(bytes, 1, room, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    return n != 0 && canvas_font_load(font, bytes, n) == 0;
}

/* The screen drawn on glass of one colour; how many pixels under the menu bar it changed. Saved when a folder was given. */
static uint32_t shoot(const char *name, int64_t now_ms, uint32_t glass) {
    char path[512];
    uint32_t changed = 0;
    for (uint32_t i = 0; i < LAYOUT_W * LAYOUT_H; i++) {
        px[i] = glass;
    }
    view_draw(&picture, &fonts, &app, now_ms);
    for (uint32_t i = 0; i < LAYOUT_W * LAYOUT_H; i++) {
        changed += px[i] != glass ? 1u : 0u;
    }
    for (uint32_t i = 0; i < LAYOUT_W * LAYOUT_TOP; i++) {
        CHECK(px[i] == glass);
    }
    if (folder != NULL) {
        snprintf(path, sizeof path, "%s/%s.png", folder, name);
        CHECK(png_save(&picture, path) == 0);
    }
    return changed;
}

/* A learner who passed the first `passed` lessons, at the lesson list. */
static void a_learner_who_passed(uint32_t passed) {
    progress_init(&progress);
    (void)progress_use(&progress, "Ada");
    for (uint32_t i = 0; i < passed; i++) {
        progress_keep_lesson(progress_current(&progress), i, 1u + i % 3u, 20);
    }
    app_init(&app, &progress, 7);
}

static void type_text(const char *text, int64_t *now_ms) {
    for (size_t i = 0; text[i] != '\0'; i++) {
        *now_ms += 220;
        (void)app_key(&app, (uint32_t)text[i], *now_ms);
    }
}

/* The whole of the drill that shows typed without a slip. */
static void type_the_drill_out(int64_t *now_ms) {
    char text[DRILL_TEXT_MAX];
    memcpy(text, app.drill.text, sizeof text);
    type_text(text + app.drill.at, now_ms);
}

static void test_the_lesson_list(void) {
    a_learner_who_passed(9);
    CHECK(app.screen == APP_LESSONS && app.lesson == 9);
    CHECK(shoot("1-lessons", 0, GLASS) > 20000);
}

static void test_an_explanation(void) {
    a_learner_who_passed(20);
    CHECK(app_key(&app, KEY_UP, 0) && app_key(&app, KEY_RETURN, 0) && app.screen == APP_EXPLAIN);
    CHECK(shoot("2-explanation", 0, GLASS) > 20000);
}

static void test_a_drill_in_progress(void) {
    int64_t now = 1000;
    a_learner_who_passed(18);
    CHECK(app_key(&app, KEY_RETURN, now) && app_key(&app, KEY_RETURN, now) && app.screen == APP_DRILL);
    type_text("Jj Kk Lx", &now);
    type_text("l Hh ", &now);
    CHECK(app.tally.misses == 1 && drill_wanted(&app.drill) == 'U');
    CHECK(shoot("3-drill", now + 2000, GLASS) > 20000);
    type_text("x", &now);
    CHECK(app_flashes(&app, now + 10));
    CHECK(shoot("4-drill-wrong-key", now + 10, GLASS) > 20000);
    CHECK(app_key(&app, KEY_ESCAPE, now + 20) && app.paused);
    CHECK(shoot("5-drill-paused", now + 30, GLASS) > 20000);
}

static void test_a_drill_without_the_aid(void) {
    int64_t now = 1000;
    uint32_t with, without;
    a_learner_who_passed(12);
    CHECK(app_key(&app, KEY_RETURN, now) && app_key(&app, KEY_RETURN, now) && app.screen == APP_DRILL);
    type_text("vvv mm", &now);
    with = shoot("6-drill-night", now, NIGHT);
    app_item(&app, APP_ITEM_AID);
    without = shoot("7-drill-aid-hidden", now, GLASS);
    CHECK(progress.aid_hidden && without < with);
}

static void test_a_result_card(void) {
    int64_t now = 1000;
    a_learner_who_passed(3);
    CHECK(app_key(&app, KEY_RETURN, now) && app_key(&app, KEY_RETURN, now));
    type_text("x;k", &now);
    while (app.screen == APP_DRILL) {
        type_the_drill_out(&now);
    }
    CHECK(app.screen == APP_RESULT && app.result.passed && confetti_flies(&app.confetti));
    for (uint32_t i = 0; i < 6; i++) {
        now += CONFETTI_STEP_MS;
        CHECK(app_tick(&app, now));
    }
    CHECK(shoot("8-result-passed", now, GLASS) > 20000);
}

static void test_a_result_that_did_not_pass(void) {
    int64_t now = 1000;
    a_learner_who_passed(3);
    CHECK(app_key(&app, KEY_RETURN, now) && app_key(&app, KEY_RETURN, now));
    while (app.screen == APP_DRILL) {
        type_text("qqq ", &now);
        type_the_drill_out(&now);
    }
    CHECK(app.screen == APP_RESULT && !app.result.passed && !confetti_flies(&app.confetti));
    CHECK(shoot("9-result-not-yet", now, GLASS) > 20000);
}

static void test_the_choices_and_the_learners(void) {
    a_learner_who_passed(17);
    app_item(&app, APP_ITEM_PRACTICE);
    CHECK(app.screen == APP_CHOICE && shoot("10-free-practice", 0, GLASS) > 20000);
    app_item(&app, APP_ITEM_TEST);
    CHECK(app_key(&app, KEY_RIGHT, 0) && shoot("11-speed-test", 0, GLASS) > 20000);
    (void)progress_use(&progress, "Grace");
    app_item(&app, APP_ITEM_LEARNER);
    CHECK(app_key(&app, 'M', 0) && app_key(&app, 'a', 0) && app_key(&app, 'x', 0));
    CHECK(app.screen == APP_LEARNER && shoot("12-learner", 0, GLASS) > 10000);
}

int main(int argc, char **argv) {
    folder = argc > 1 ? argv[1] : NULL;
    CHECK(load(&words_font, words_ttf, sizeof words_ttf, "third_party/fonts/inter/Inter-Medium.ttf"));
    CHECK(load(&text_font, text_ttf, sizeof text_ttf, "third_party/fonts/go/Go-Mono.ttf"));
    if (check_failures != 0) {
        return 1;
    }
    RUN(test_the_lesson_list);
    RUN(test_an_explanation);
    RUN(test_a_drill_in_progress);
    (void)look_take(look_word(true, (struct theme_rgb){36, 44, 70}));
    RUN(test_a_drill_without_the_aid);
    (void)look_take(0);
    RUN(test_a_result_card);
    RUN(test_a_result_that_did_not_pass);
    RUN(test_the_choices_and_the_learners);
    return check_failures != 0;
}
