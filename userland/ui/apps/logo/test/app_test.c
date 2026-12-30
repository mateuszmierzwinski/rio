/* app: the whole program without its window: lines typed and run, a run
 * that never holds the loop and always stops, the lesson's task solved and
 * its stars kept, files asked about before they are written over. */
#include "app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app_parts.h"
#include "check.h"
#include "keys.h"
#include "layout.h"

static struct app app;
static uint64_t now, looks;
static char home[STORE_PATH - 128u];

/* A clock that goes one millisecond on each time it is looked at. */
static uint64_t clock_ms(void) {
    looks++;
    return ++now;
}

static void begin(const char *where) {
    app_end(&app);
    CHECK(app_begin(&app, where, clock_ms));
}

static void press(enum layout_part part, uint32_t index) {
    struct canvas_rect box = layout_box(part, index);
    (void)app_press(&app, box.x + box.w / 2, box.y + box.h / 2);
}

static void type(const char *text) {
    for (; *text != '\0'; text++) {
        (void)app_key(&app, *text == '\n' ? KEY_RETURN : (uint32_t)(unsigned char)*text, true);
    }
}

/* The run carried on until it ends; false when it did not within many ticks. */
static bool finish(void) {
    for (int ticks = 0; ticks < 300000 && (app.running || app.walking); ticks++) {
        app_tick(&app);
    }
    return !app.running && !app.walking;
}

static const char *newest(void) {
    const struct logbook_line *line = logbook_recent(&app.log, 0);
    return line != NULL ? line->text : "";
}

static void write_program(const char *text) {
    textarea_set(&app.editor, text, (uint32_t)strlen(text));
}

static void test_it_begins_with_the_first_lesson(void) {
    begin(NULL);
    CHECK(app.tutor.stage == TUTOR_TELLING && app.tutor.lesson == 0 && app.has_target && app.style == STYLE_CLASSIC);
    CHECK(app.focus == FOCUS_LINE && app.stale && app.field_stale.w == LAYOUT_FIELD_W && app.progress_file[0] == '\0');
    CHECK(app_patience(&app) == 1000);
}

static void test_a_line_typed_is_run(void) {
    begin(NULL);
    app.speed = SPEED_AT_ONCE;
    type("fd 100\n");
    CHECK(app.running && finish() && app.turtle.y == 100.0 && app.shown.y == 100.0 && app.field.drawn == 1);
    CHECK(strcmp(logbook_recent(&app.log, 0)->text, "> fd 100") == 0 && app.line.n == 0);
    type("print 2 + 3\n");
    CHECK(finish() && strcmp(newest(), "5") == 0);
    type("make \"n 7\n");
    CHECK(finish());
    type("print :n\n");
    CHECK(finish() && strcmp(newest(), "7") == 0); /* a value outlives its line */
}

static void test_a_mistake_is_said_and_puzzles_the_tutor(void) {
    begin(NULL);
    type("fdd 100\n");
    CHECK(!app.running && strcmp(newest(), "I don't know how to fdd. Did you mean fd?") == 0 && app.tutor.face == FACE_PUZZLED);
    write_program("fd 10\nprint 1 / 0");
    (void)app_command(&app, DO_RUN);
    CHECK(finish() && strcmp(newest(), "Line 2: I can't divide by zero. Nobody can!") == 0);
    type("fd 5\n");
    CHECK(app.tutor.face == FACE_EXPLAINING); /* a good line and the tutor is at ease again */
}

static void test_the_line_knows_what_the_program_teaches(void) {
    begin(NULL);
    app.speed = SPEED_AT_ONCE;
    write_program("to tri :s\n repeat 3 [fd :s rt 120]\nend\nprint 99");
    type("tri 50\n");
    CHECK(finish() && app.turtle.segments == 3 && strcmp(newest(), "> tri 50") == 0); /* and its print did not run */
    write_program("to tri\n fdd 1\nend");
    type("tri\n");
    CHECK(strncmp(newest(), "In the program, line 2: ", 24) == 0);
}

static void test_an_endless_loop_never_holds_and_always_stops(void) {
    static const char *const endless[STYLES] = {"to forever fd 1 bk 1 forever2 end to forever2 forever end repeat 99999999 [repeat 99999999 [fd 1 bk 1]]",
                                               "while (1) { move_turtle(1); move_back(1); }"};
    for (int style = 0; style < STYLES; style++) {
        for (int speed = 0; speed < SPEEDS; speed++) {
            begin(NULL);
            (void)app_command(&app, style == STYLE_C ? DO_STYLE_C : DO_STYLE_CLASSIC);
            (void)app_command(&app, (enum app_command)(DO_SPEED + speed));
            write_program(endless[style]);
            (void)app_command(&app, DO_RUN);
            for (int tick = 0; tick < 50; tick++) {
                uint64_t before = looks;
                app_tick(&app);
                CHECK(looks - before <= 40u); /* a tick is a slice of a few milliseconds, never the whole run */
            }
            CHECK(app.running);
            press(PART_STOP, 0);
            CHECK(!app.running && !app.walking && strcmp(newest(), "Stopped.") == 0);
            app_tick(&app);
            CHECK(!app.running);
        }
    }
}

static void test_a_run_left_alone_ends_at_the_step_bound(void) {
    begin(NULL);
    app.speed = SPEED_AT_ONCE;
    write_program("repeat 99999999 [repeat 99999999 [make \"a 1]]");
    (void)app_command(&app, DO_RUN);
    CHECK(finish() && strstr(newest(), "ran for a very long time") != NULL);
}

static void test_escape_stops_too(void) {
    begin(NULL);
    write_program("repeat 99999999 [fd 1 bk 1]");
    (void)app_key(&app, KEY_F5, true);
    app_tick(&app);
    CHECK(app.running);
    (void)app_key(&app, KEY_ESCAPE, true);
    CHECK(!app.running);
}

static void test_slow_shows_the_way_and_step_waits(void) {
    begin(NULL);
    (void)app_command(&app, DO_SPEED + SPEED_SLOW);
    type("fd 100\n");
    app_tick(&app);
    CHECK(app.walking && app.turtle.y == 100.0 && app_patience(&app) == 16);
    app_tick(&app);
    CHECK(app.shown.y > 0.0 && app.shown.y < 100.0 && app.field.drawn == 0); /* on its way: the line is not in the picture yet */
    CHECK(finish() && app.shown.y == 100.0 && app.field.drawn == 1);
    begin(NULL);
    (void)app_command(&app, DO_SPEED + SPEED_STEP);
    type("fd 10 rt 90 fd 10\n");
    for (int tick = 0; tick < 2000 && !app.holding; tick++) {
        app_tick(&app);
    }
    CHECK(app.holding && app.running && app.turtle.y == 10.0 && app.turtle.heading == 0.0 && app_patience(&app) == 1000);
    for (int tick = 0; tick < 100; tick++) {
        app_tick(&app);
    }
    CHECK(app.turtle.heading == 0.0); /* it waits */
    press(PART_NEXT_STEP, 0);
    for (int tick = 0; tick < 2000 && !app.holding; tick++) {
        app_tick(&app);
    }
    CHECK(app.holding && app.turtle.heading == 90.0);
}

static void test_wait_rests_without_holding(void) {
    begin(NULL);
    (void)app_command(&app, DO_SPEED + SPEED_FAST);
    type("wait 60 fd 10\n");
    app_tick(&app);
    CHECK(app.running && app.turtle.y == 0.0 && app_patience(&app) > 0 && app_patience(&app) <= 100);
    CHECK(finish() && app.turtle.y == 10.0);
}

static void test_a_task_solved_earns_stars(void) {
    char path[PROGRESS_PATH];
    struct progress kept;
    begin(home);
    app.speed = SPEED_AT_ONCE;
    press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1), press(PART_TUTOR_BUTTON, 1);
    CHECK(app.tutor.stage == TUTOR_TASK);
    type("fd 60\n");
    CHECK(finish() && app.tutor.stage == TUTOR_TASK && app.tutor.face == FACE_EXPLAINING); /* not yet, and nobody scolds */
    press(PART_TUTOR_BUTTON, 2);
    CHECK(app.tutor.face == FACE_PUZZLED && strstr(app.tutor.answer, "too small") != NULL);
    type("fd 40\n");
    CHECK(finish() && app.tutor.stage == TUTOR_SOLVED && app.tutor.face == FACE_CHEERING && app.progress.stars[0] == 3);
    CHECK(progress_path(home, path, sizeof path) && progress_load(path, &kept) && kept.stars[0] == 3);
    press(PART_TUTOR_BUTTON, 1);
    CHECK(app.tutor.lesson == 1 && app.tutor.stage == TUTOR_TELLING && app.turtle.segments == 0);
    begin(home);
    CHECK(app.tutor.lesson == 1 && app.progress.stars[0] == 3); /* the next time, it goes on where it was */
}

static void test_the_example_runs_from_its_button(void) {
    begin(NULL);
    app.speed = SPEED_AT_ONCE;
    press(PART_TUTOR_BUTTON, 2);
    CHECK(finish() && strcmp(app.editor.text, "forward 50") == 0 && app.turtle.y == 50.0 && !app.editor.modified);
    (void)app_command(&app, DO_STYLE_C);
    CHECK(app.editor.n == 0 && app.style == STYLE_C && app.tutor.style == STYLE_C); /* an untouched example goes with its style */
    press(PART_STYLE, 0);
    CHECK(app.style == STYLE_CLASSIC);
    press(PART_EDITOR, 0);
    CHECK(app.focus == FOCUS_EDITOR);
    type("fd 1");
    CHECK(app.editor.modified);
    press(PART_TUTOR_BUTTON, 2);
    CHECK(app.card == CARD_QUESTION && strcmp(app.editor.text, "fd 1") == 0); /* the child's own program is asked about first */
    (void)app_key(&app, KEY_ESCAPE, true);
    CHECK(app.card == CARD_NONE && strcmp(app.editor.text, "fd 1") == 0);
    press(PART_TUTOR_BUTTON, 2);
    (void)app_key(&app, KEY_RETURN, true);
    CHECK(strcmp(app.editor.text, "forward 50") == 0);
}

static void test_in_the_c_like_style_a_line_needs_no_semicolon(void) {
    begin(NULL);
    app.speed = SPEED_AT_ONCE;
    (void)app_command(&app, DO_STYLE_C);
    type("move_turtle(30)\n");
    CHECK(finish() && app.turtle.y == 30.0);
    type("turn_right(90); move_turtle(5);\n");
    CHECK(finish() && app.turtle.x == 5.0);
    type("repeat (2) { move_turtle(5); }\n");
    CHECK(finish() && app.turtle.x == 15.0);
}

static void test_lessons_and_free_play(void) {
    struct canvas_rect row;
    begin(NULL);
    CHECK(app_command(&app, DO_LESSONS) == ASK_NOTHING && app.card == CARD_LESSONS);
    row = layout_card_part(true, PART_CARD_LESSON, 6);
    (void)app_press(&app, row.x + 5, row.y + 5);
    CHECK(app.card == CARD_NONE && app.tutor.lesson == 6);
    (void)app_command(&app, DO_NEXT_LESSON);
    CHECK(app.tutor.lesson == 7);
    (void)app_command(&app, DO_PREVIOUS_LESSON), (void)app_command(&app, DO_PREVIOUS_LESSON);
    CHECK(app.tutor.lesson == 5);
    (void)app_command(&app, DO_FREE_PLAY);
    CHECK(app.tutor.stage == TUTOR_FREE && !app.has_target);
    app.speed = SPEED_AT_ONCE;
    press(PART_TUTOR_BUTTON, 1);
    CHECK(finish() && strstr(app.editor.text, "to side") != NULL && app.turtle.segments > 100); /* the snowflake */
    press(PART_TUTOR_BUTTON, 4);
    CHECK(app.card == CARD_LESSONS);
    (void)app_press(&app, 2, LAYOUT_TOP + 2); /* beside the card: put away */
    CHECK(app.card == CARD_NONE);
    (void)app_command(&app, DO_STYLE_C), (void)app_command(&app, DO_PREVIOUS_LESSON);
    CHECK(app.tutor.lesson == 20);
    (void)app_command(&app, DO_STYLE_CLASSIC);
    CHECK(app.tutor.stage == TUTOR_FREE); /* a lesson classic Logo does not have */
}

static void test_keys(void) {
    begin(NULL);
    CHECK(app_key(&app, KEY_F1, true) == ASK_NOTHING && app.card == CARD_HELP);
    type("fd 100\n");
    CHECK(app.line.n == 0 && app.turtle.segments == 0 && app.card == CARD_NONE); /* Return put the page away; nothing was typed under it */
    (void)app_key(&app, KEY_CONTROL_L, true);
    CHECK(app_key(&app, 'q', true) == ASK_QUIT && app_key(&app, 'o', true) == ASK_OPEN && app_key(&app, 's', true) == ASK_SAVE_AS);
    (void)app_key(&app, 'e', true);
    CHECK(app.focus == FOCUS_EDITOR);
    (void)app_key(&app, 'g', true);
    CHECK(app.grid && app.line.n == 0 && app.editor.n == 0); /* a shortcut types nothing */
    (void)app_key(&app, KEY_CONTROL_L, false);
    (void)app_key(&app, 'g', true), (void)app_key(&app, 'g', false);
    CHECK(strcmp(app.editor.text, "g") == 0);
    press(PART_CMDLINE, 0), (void)app_key(&app, KEY_TAB, true);
    CHECK(app.focus == FOCUS_EDITOR);
}

static void test_files(void) {
    char path[STORE_PATH];
    struct stat st;
    begin(home);
    write_program("fd 100");
    app.editor.modified = true;
    CHECK(app_command(&app, DO_SAVE) == ASK_SAVE_AS); /* no name yet: one is asked for */
    snprintf(path, sizeof path, "%s/square", home);
    app_save_as(&app, path);
    snprintf(path, sizeof path, "%s/square.logo", home);
    CHECK(strcmp(app.path, path) == 0 && stat(path, &st) == 0 && st.st_size == 6 && !app.editor.modified);
    write_program("fd 200"), app.editor.modified = true;
    CHECK(app_command(&app, DO_SAVE) == ASK_NOTHING && stat(path, &st) == 0 && st.st_size == 6 + 0); /* Save writes its own file */
    app_save_as(&app, path);
    CHECK(app.card == CARD_QUESTION); /* a name that is taken: asked first */
    (void)app_key(&app, KEY_ESCAPE, true);
    write_program("fd 12345");
    app_save_as(&app, path), (void)app_key(&app, KEY_ESCAPE, true);
    CHECK(stat(path, &st) == 0 && st.st_size == 6); /* No: as it was */
    app_save_as(&app, path), (void)app_key(&app, KEY_RETURN, true);
    CHECK(stat(path, &st) == 0 && st.st_size == 8);
}

static void test_a_file_says_its_style(void) {
    char path[STORE_PATH], other[STORE_PATH], folder[STORE_PATH], name[64];
    struct stat st;
    snprintf(path, sizeof path, "%s/square.logo", home);
    (void)app_command(&app, DO_STYLE_C);
    write_program("move_turtle(5);");
    app_save_as(&app, path); /* the classic ending on a C-like program */
    snprintf(other, sizeof other, "%s/square.clogo", home);
    CHECK(strcmp(app.path, other) == 0 && stat(other, &st) == 0);
    app_open(&app, path);
    CHECK(app.style == STYLE_CLASSIC && strcmp(app.editor.text, "fd 12345") == 0 && strcmp(app.path, path) == 0); /* the style follows the file */
    app_open(&app, other);
    CHECK(app.style == STYLE_C && strcmp(app.editor.text, "move_turtle(5);") == 0);
    app_folder(&app, folder, sizeof folder), app_offered_name(&app, name, sizeof name);
    CHECK(strcmp(folder, home) == 0 && strcmp(name, "square.clogo") == 0);
    snprintf(other, sizeof other, "%s/nothing.logo", home);
    app_open(&app, other);
    CHECK(strstr(newest(), "Not opened: there is no such file") != NULL && app.style == STYLE_C);
}

static void test_a_picture_is_saved(void) {
    char path[STORE_PATH];
    unsigned char head[8] = {0};
    FILE *file;
    begin(home);
    app.speed = SPEED_AT_ONCE;
    type("repeat 4 [fd 50 rt 90]\n");
    CHECK(finish());
    CHECK(app_command(&app, DO_SAVE_PICTURE) == ASK_SAVE_PICTURE);
    snprintf(path, sizeof path, "%s/drawing", home);
    app_save_picture(&app, path);
    snprintf(path, sizeof path, "%s/drawing.png", home);
    file = fopen(path, "rb");
    CHECK(file != NULL && fread(head, 1, 8, file) == 8 && memcmp(head, "\x89PNG\r\n\x1a\n", 8) == 0);
    if (file != NULL) {
        fclose(file);
    }
    app_save_picture(&app, path);
    CHECK(app.card == CARD_QUESTION);
    (void)app_key(&app, KEY_ESCAPE, true);
}

static void test_a_link_is_not_written_through(void) {
    char link[STORE_PATH], victim[STORE_PATH];
    snprintf(victim, sizeof victim, "%s/victim", home), snprintf(link, sizeof link, "%s/trap.png", home);
    CHECK(symlink(victim, link) == 0);
    app_save_picture(&app, link);
    CHECK(access(victim, F_OK) != 0 && strstr(newest(), "link") != NULL);
    snprintf(link, sizeof link, "%s/trap.logo", home);
    CHECK(symlink(victim, link) == 0);
    app_save_as(&app, link);
    CHECK(access(victim, F_OK) != 0 && strstr(newest(), "Not saved") != NULL);
}

static void test_unsaved_changes_are_asked_about(void) {
    begin(NULL);
    press(PART_EDITOR, 0), type("fd 1");
    CHECK(app_command(&app, DO_NEW) == ASK_NOTHING && app.card == CARD_QUESTION && app.editor.n == 4);
    (void)app_press(&app, layout_card_part(false, PART_CARD_ANSWER, 1).x + 3, layout_card_part(false, PART_CARD_ANSWER, 1).y + 3);
    CHECK(app.card == CARD_NONE && app.editor.n == 4);
    CHECK(app_command(&app, DO_QUIT) == ASK_NOTHING && app.card == CARD_QUESTION);
    CHECK(app_press(&app, layout_card_part(false, PART_CARD_ANSWER, 0).x + 3, layout_card_part(false, PART_CARD_ANSWER, 0).y + 3) == ASK_QUIT);
    CHECK(app_command(&app, DO_OPEN) == ASK_NOTHING && app_key(&app, KEY_RETURN, true) == ASK_OPEN);
    (void)app_command(&app, DO_NEW), (void)app_key(&app, KEY_RETURN, true);
    CHECK(app.editor.n == 0 && app_command(&app, DO_QUIT) == ASK_QUIT && app_command(&app, DO_NEW) == ASK_NOTHING);
}

static void test_the_title(void) {
    char title[64];
    begin(NULL);
    app_window_title(&app, title, sizeof title);
    CHECK(strcmp(title, "Logo") == 0);
    press(PART_EDITOR, 0), type("x");
    app_window_title(&app, title, sizeof title);
    CHECK(strcmp(title, "* - Logo") == 0);
    snprintf(app.path, sizeof app.path, "/root/Documents/Logo/house.logo");
    app_window_title(&app, title, sizeof title);
    CHECK(strcmp(title, "house.logo* - Logo") == 0);
}

int main(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(home, sizeof home, "%s/home-%ld", tmp != NULL ? tmp : "/tmp", (long)getpid());
    CHECK(mkdir(home, 0700) == 0);
    RUN(test_it_begins_with_the_first_lesson);
    RUN(test_a_line_typed_is_run);
    RUN(test_a_mistake_is_said_and_puzzles_the_tutor);
    RUN(test_the_line_knows_what_the_program_teaches);
    RUN(test_an_endless_loop_never_holds_and_always_stops);
    RUN(test_a_run_left_alone_ends_at_the_step_bound);
    RUN(test_escape_stops_too);
    RUN(test_slow_shows_the_way_and_step_waits);
    RUN(test_wait_rests_without_holding);
    RUN(test_a_task_solved_earns_stars);
    RUN(test_the_example_runs_from_its_button);
    RUN(test_in_the_c_like_style_a_line_needs_no_semicolon);
    RUN(test_lessons_and_free_play);
    RUN(test_keys);
    RUN(test_files);
    RUN(test_a_file_says_its_style);
    RUN(test_a_picture_is_saved);
    RUN(test_a_link_is_not_written_through);
    RUN(test_unsaved_changes_are_asked_about);
    RUN(test_the_title);
    app_end(&app);
    return check_failures != 0;
}
