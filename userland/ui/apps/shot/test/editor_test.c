/* editor: the choices, drawing with each tool, typing and moving a label, erasing, and taking back. */
#include "editor.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "keytext.h"

static struct editor *e;

static struct geom_point at(int32_t x, int32_t y) {
    return (struct geom_point){x, y};
}

static void type(const char *keys) {
    for (; *keys != '\0'; keys++) {
        CHECK(editor_key(e, (uint32_t)(unsigned char)*keys));
    }
}

static void test_the_choices(void) {
    editor_init(e, NULL);
    CHECK(e->tool == TOOL_PEN && e->colour == 0 && e->size == 1 && editor_colour(0) == 0xffe5342bu);
    CHECK(editor_choose_tool(e, TOOL_ERASER) && editor_choose_colour(e, 5) && editor_choose_size(e, 2));
    CHECK(e->tool == TOOL_ERASER && editor_colour(e->colour) == 0xffffffffu && e->size == 2);
    CHECK(editor_thickness(TOOL_PEN, 0) == 3 && editor_thickness(TOOL_TEXT, 2) == 48 && editor_thickness(TOOL_HIGHLIGHT, 1) == 24);
    editor_free(e);
}

static void test_choices_there_are_none_of(void) {
    editor_init(e, NULL);
    CHECK(!editor_choose_tool(e, EDITOR_TOOLS) && !editor_choose_colour(e, EDITOR_COLOURS) && !editor_choose_size(e, EDITOR_SIZES));
    CHECK(e->tool == TOOL_PEN && e->colour == 0 && e->size == 1);
    CHECK(editor_colour(99) == editor_colour(0) && editor_thickness(EDITOR_TOOLS, 0) == 0 && editor_thickness(TOOL_PEN, 3) == 0);
    CHECK(editor_thickness(TOOL_ERASER, 1) == 0);
    editor_free(e);
}

static void test_a_stroke_is_drawn(void) {
    editor_init(e, NULL);
    CHECK(editor_press(e, at(10, 10)) && e->doing == EDITOR_DRAWING);
    CHECK(editor_move(e, at(20, 20)) && !editor_move(e, at(20, 20)) && editor_release(e, at(30, 20)));
    CHECK(e->doing == EDITOR_IDLE && e->marks.count == 1 && e->marks.mark[0].points == 3 && e->marks.mark[0].size == 6);
    CHECK(!editor_move(e, at(90, 90)) && e->marks.mark[0].points == 3); /* the button is up: nothing is drawn */
    editor_free(e);
}

static void test_an_arrow_of_no_length_is_none(void) {
    editor_init(e, NULL);
    CHECK(editor_choose_tool(e, TOOL_ARROW) && editor_press(e, at(10, 10)) && editor_release(e, at(10, 10)));
    CHECK(e->marks.count == 0 && e->doing == EDITOR_IDLE && !editor_undo(e));
    CHECK(editor_press(e, at(10, 10)) && editor_release(e, at(60, 10)) && e->marks.count == 1);
    CHECK(e->marks.mark[0].kind == MARK_ARROW && e->marks.mark[0].b.x == 60);
    editor_free(e);
}

static void test_a_label_is_typed_and_finished(void) {
    editor_init(e, NULL);
    CHECK(!editor_key(e, 'a')); /* no label open: the key is not the editor's */
    CHECK(editor_choose_tool(e, TOOL_TEXT) && editor_press(e, at(50, 50)) && e->doing == EDITOR_TYPING);
    type("Hix");
    CHECK(editor_key(e, KEY_BACKSPACE) && editor_key(e, KEY_SHIFT_L) && strcmp(marks_open(&e->marks)->text, "Hi") == 0);
    CHECK(marks_open(&e->marks)->b.x > 0 && marks_open(&e->marks)->b.y == 40); /* measured as it is typed */
    CHECK(editor_key(e, KEY_RETURN) && e->doing == EDITOR_IDLE && e->marks.count == 1);
    CHECK(strcmp(e->marks.mark[0].text, "Hi") == 0 && e->marks.mark[0].size == 32);
    editor_free(e);
}

static void test_a_label_is_abandoned(void) {
    editor_init(e, NULL);
    CHECK(editor_choose_tool(e, TOOL_TEXT) && editor_press(e, at(50, 50)));
    type("gone");
    CHECK(editor_key(e, KEY_ESCAPE) && e->doing == EDITOR_IDLE && e->marks.count == 0 && marks_open(&e->marks) == NULL);
    CHECK(editor_press(e, at(50, 50)) && editor_key(e, KEY_RETURN) && e->marks.count == 0); /* no words: no label */
    editor_free(e);
}

static void test_a_finished_label_is_moved(void) {
    editor_init(e, NULL);
    CHECK(editor_choose_tool(e, TOOL_TEXT) && editor_press(e, at(50, 50)));
    type("move me");
    CHECK(editor_key(e, KEY_RETURN));
    CHECK(!editor_press(e, at(55, 60)) && e->doing == EDITOR_MOVING);
    CHECK(editor_move(e, at(65, 80)) && editor_release(e, at(75, 90)) && e->doing == EDITOR_IDLE);
    CHECK(e->marks.mark[0].a.x == 70 && e->marks.mark[0].a.y == 80 && e->marks.count == 1);
    CHECK(editor_undo(e) && e->marks.mark[0].a.x == 50 && e->marks.mark[0].a.y == 50); /* the whole way is one step */
    CHECK(editor_press(e, at(300, 300)) && e->doing == EDITOR_TYPING); /* beside every label: a new one */
    editor_free(e);
}

static void test_the_eraser_hides_marks_only(void) {
    editor_init(e, NULL);
    CHECK(editor_press(e, at(10, 10)) && editor_release(e, at(60, 10)));
    CHECK(editor_choose_tool(e, TOOL_ERASER) && !editor_press(e, at(30, 40)) && e->doing == EDITOR_ERASING); /* nothing there */
    CHECK(editor_move(e, at(30, 12)) && e->marks.mark[0].erased && !editor_move(e, at(31, 12)));
    CHECK(editor_release(e, at(31, 12)) && e->doing == EDITOR_IDLE && e->marks.count == 1);
    CHECK(editor_undo(e) && !e->marks.mark[0].erased);
    editor_free(e);
}

static void test_taking_back_and_discarding(void) {
    uint32_t changes;
    editor_init(e, NULL);
    CHECK(!editor_undo(e) && !editor_redo(e));
    CHECK(editor_press(e, at(10, 10)) && editor_release(e, at(60, 10)) && editor_undo(e) && e->marks.count == 0);
    CHECK(editor_redo(e) && e->marks.count == 1 && !editor_redo(e));
    CHECK(editor_choose_tool(e, TOOL_TEXT) && editor_press(e, at(200, 200)));
    type("x");
    CHECK(editor_undo(e) && e->marks.count == 1 && e->doing == EDITOR_IDLE); /* the label is finished, then taken back */
    changes = e->marks.changes;
    editor_discard(e);
    CHECK(e->marks.count == 0 && e->marks.changes != changes && !editor_undo(e) && e->tool == TOOL_TEXT);
    editor_free(e);
}

int main(void) {
    e = malloc(sizeof *e);
    if (e == NULL) {
        return 1;
    }
    RUN(test_the_choices);
    RUN(test_choices_there_are_none_of);
    RUN(test_a_stroke_is_drawn);
    RUN(test_an_arrow_of_no_length_is_none);
    RUN(test_a_label_is_typed_and_finished);
    RUN(test_a_label_is_abandoned);
    RUN(test_a_finished_label_is_moved);
    RUN(test_the_eraser_hides_marks_only);
    RUN(test_taking_back_and_discarding);
    free(e);
    return check_failures != 0;
}
