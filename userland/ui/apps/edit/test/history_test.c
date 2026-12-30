/* history, editor: changes taken back and done again, typing joined into words, the bound on what is kept, the selection. */
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "editor.h"
#include "history.h"

static bool holds(const struct editor *e, const char *text) {
    char out[4096];
    uint32_t n = (uint32_t)strlen(text);
    return e->text.length == n && n < sizeof out && buffer_copy(&e->text, 0, n, out) == n && memcmp(out, text, n) == 0;
}

static void type(struct editor *e, const char *text) {
    for (const char *c = text; *c != '\0'; c++) {
        CHECK(editor_type(e, c, 1));
    }
}

static void test_undo_and_redo(void) {
    struct editor e;
    CHECK(editor_init(&e, "abc", 3));
    CHECK(!editor_undo(&e) && !editor_redo(&e)); /* nothing yet */
    editor_go(&e, 3, false);
    CHECK(editor_put(&e, "\n", 1) && editor_put(&e, "pasted", 6) && holds(&e, "abc\npasted"));
    CHECK(editor_undo(&e) && holds(&e, "abc\n") && e.caret == 4);
    CHECK(editor_undo(&e) && holds(&e, "abc") && e.caret == 3);
    CHECK(!editor_undo(&e));
    CHECK(editor_redo(&e) && editor_redo(&e) && holds(&e, "abc\npasted") && e.caret == 10 && !editor_redo(&e));
    CHECK(editor_undo(&e) && editor_put(&e, "X", 1) && holds(&e, "abc\nX"));
    CHECK(!editor_redo(&e)); /* the text went another way: nothing to do again */
    editor_free(&e);
}

static void test_typing_is_undone_by_words(void) {
    struct editor e;
    CHECK(editor_init(&e, NULL, 0));
    type(&e, "hello big  world");
    CHECK(editor_undo(&e) && holds(&e, "hello big"));
    CHECK(editor_undo(&e) && holds(&e, "hello"));
    CHECK(editor_undo(&e) && holds(&e, ""));
    CHECK(editor_redo(&e) && holds(&e, "hello") && e.caret == 5);
    type(&e, "!");
    CHECK(holds(&e, "hello!") && editor_undo(&e) && holds(&e, "hello")); /* after a redo typing begins a step of its own */
    editor_free(&e);
}

static void test_a_selection_is_replaced_in_one_step(void) {
    struct editor e;
    uint32_t from, to, n = 0;
    char *copy;
    CHECK(editor_init(&e, "one two three", 13));
    editor_go(&e, 4, false);
    editor_go(&e, 7, true);
    CHECK(editor_selection(&e, &from, &to) && from == 4 && to == 7);
    copy = editor_selected(&e, &n);
    CHECK(copy != NULL && n == 3 && memcmp(copy, "two", 3) == 0);
    free(copy);
    type(&e, "2");
    CHECK(holds(&e, "one 2 three") && e.caret == 5 && !editor_selection(&e, &from, &to));
    CHECK(editor_undo(&e) && holds(&e, "one two three")); /* the selection is back with one undo */
    CHECK(editor_selected(&e, &n) == NULL && n == 0);     /* nothing selected: nothing to copy */
    editor_free(&e);
}

static void test_erasing(void) {
    struct editor e;
    CHECK(editor_init(&e, "a\xc5\xbc" "c", 4));
    CHECK(!editor_erase(&e, false)); /* at the start there is nothing before */
    editor_go(&e, 3, false);
    CHECK(editor_erase(&e, false) && holds(&e, "ac") && e.caret == 1); /* a whole character, both its bytes */
    CHECK(editor_erase(&e, true) && holds(&e, "a"));
    CHECK(!editor_erase(&e, true)); /* at the end there is nothing after */
    CHECK(editor_erase(&e, false) && holds(&e, ""));
    CHECK(editor_undo(&e) && holds(&e, "a\xc5\xbc" "c")); /* erased one after another: one step */
    editor_select_all(&e);
    CHECK(editor_erase(&e, false) && holds(&e, "") && editor_undo(&e) && holds(&e, "a\xc5\xbc" "c"));
    editor_free(&e);
}

static void test_motions(void) {
    struct editor e;
    uint32_t from, to;
    CHECK(editor_init(&e, "one two\nthree", 13));
    CHECK(editor_target(&e, MOVE_RIGHT, false) == 1 && editor_target(&e, MOVE_LEFT, false) == 0);
    CHECK(editor_target(&e, MOVE_WORD_RIGHT, false) == 3 && editor_target(&e, MOVE_TEXT_END, false) == 13);
    editor_go(&e, 7, false);
    CHECK(editor_target(&e, MOVE_WORD_LEFT, false) == 4 && editor_target(&e, MOVE_TEXT_START, false) == 0);
    editor_go(&e, 2, false);
    editor_go(&e, 6, true);
    CHECK(editor_target(&e, MOVE_LEFT, false) == 2 && editor_target(&e, MOVE_RIGHT, false) == 6); /* a selection let go: to its ends */
    CHECK(editor_target(&e, MOVE_RIGHT, true) == 7);
    editor_select_word(&e, 5);
    CHECK(editor_selection(&e, &from, &to) && from == 4 && to == 7);
    editor_select_all(&e);
    CHECK(editor_selection(&e, &from, &to) && from == 0 && to == 13);
    editor_free(&e);
}

static void test_modified_follows_the_saved_state(void) {
    struct editor e;
    CHECK(editor_init(&e, "x", 1));
    CHECK(!editor_modified(&e));
    type(&e, "ab");
    CHECK(editor_modified(&e));
    editor_saved(&e);
    CHECK(!editor_modified(&e));
    type(&e, "c"); /* typing after a save does not join what was saved */
    CHECK(editor_modified(&e));
    CHECK(editor_undo(&e) && holds(&e, "abx") && !editor_modified(&e)); /* back at what was saved */
    CHECK(editor_undo(&e) && editor_modified(&e));
    CHECK(editor_redo(&e) && !editor_modified(&e));
    editor_free(&e);
}

static void test_text_that_does_not_fit_is_refused(void) {
    struct editor e;
    char *big = malloc(BUFFER_BYTES_MAX);
    CHECK(big != NULL && editor_init(&e, "ab", 2));
    memset(big, 'x', BUFFER_BYTES_MAX);
    editor_go(&e, 1, false);
    CHECK(!editor_put(&e, big, BUFFER_BYTES_MAX) && holds(&e, "ab") && !editor_modified(&e));
    editor_select_all(&e);
    CHECK(editor_put(&e, big, BUFFER_BYTES_MAX) && e.text.length == BUFFER_BYTES_MAX); /* in place of the selection it fits */
    CHECK(editor_undo(&e) && holds(&e, "ab"));
    editor_free(&e);
    free(big);
}

/* More steps than are kept: the oldest are forgotten, the newest still undo, and the text counts as changed for good. */
static void test_the_history_is_bounded(void) {
    struct buffer b;
    struct history h;
    uint32_t caret = 0, undone = 0;
    CHECK(buffer_init(&b, NULL, 0));
    history_init(&h);
    for (uint32_t i = 0; i < HISTORY_STEPS_MAX + 100u; i++) {
        history_begin(&h);
        CHECK(history_insert(&h, &b, b.length, "ab", 2, false));
    }
    CHECK(h.count == HISTORY_STEPS_MAX && h.bytes == (size_t)HISTORY_STEPS_MAX * 2u);
    while (history_undo(&h, &b, &caret)) {
        undone++;
    }
    CHECK(undone == HISTORY_STEPS_MAX && b.length == 200); /* the first hundred stay */
    CHECK(history_modified(&h));
    history_free(&h);
    buffer_free(&b);
}

/* More bytes than are kept: three changes of 12 MiB each are past the 32 MiB bound, so the first is forgotten. */
static void test_the_history_bytes_are_bounded(void) {
    struct buffer b;
    struct history h;
    uint32_t caret = 0, size = 12u << 20;
    char *big = malloc(size);
    CHECK(big != NULL && buffer_init(&b, NULL, 0));
    memset(big, 'x', size);
    history_init(&h);
    for (int i = 0; i < 3; i++) {
        history_begin(&h);
        CHECK(history_insert(&h, &b, 0, big, size, false));
        history_begin(&h);
        history_delete(&h, &b, 0, size);
    }
    CHECK(h.bytes <= HISTORY_BYTES_MAX && h.count == 2);
    CHECK(history_undo(&h, &b, &caret) && b.length == size && history_undo(&h, &b, &caret) && b.length == 0);
    CHECK(!history_undo(&h, &b, &caret));
    history_free(&h);
    buffer_free(&b);
    free(big);
}

static void test_a_range_is_replaced_in_one_step(void) {
    struct editor e;
    CHECK(editor_init(&e, "one two three", 13));
    editor_go(&e, 2, false);
    CHECK(editor_replace(&e, 4, 7, "2", 1) && holds(&e, "one 2 three") && e.caret == 5 && e.anchor == 5);
    CHECK(editor_undo(&e) && holds(&e, "one two three") && !editor_undo(&e)); /* one step, though bytes went out and in */
    CHECK(editor_redo(&e) && holds(&e, "one 2 three"));
    CHECK(editor_replace(&e, 3, 3, "!", 1) && holds(&e, "one! 2 three")); /* nothing out, something in */
    CHECK(editor_replace(&e, 0, 4, "", 0) && holds(&e, " 2 three") && e.caret == 0); /* something out, nothing in */
    CHECK(editor_replace(&e, 6, 900, "o", 1) && holds(&e, " 2 thro")); /* an end past the text's is the text's */
    editor_free(&e);
}

static void test_a_replacement_that_does_not_fit_is_refused(void) {
    struct editor e;
    char *big = malloc(BUFFER_BYTES_MAX);
    CHECK(big != NULL && editor_init(&e, "abc", 3));
    memset(big, 'x', BUFFER_BYTES_MAX);
    CHECK(!editor_replace(&e, 1, 2, big, BUFFER_BYTES_MAX - 1u) && holds(&e, "abc")); /* one byte too many: nothing changed */
    CHECK(editor_replace(&e, 1, 2, big, BUFFER_BYTES_MAX - 2u) && e.text.length == BUFFER_BYTES_MAX);
    editor_free(&e);
    free(big);
}

static void test_whole_lines(void) {
    struct editor e;
    uint32_t from = 9, to = 9;
    CHECK(editor_init(&e, "aa\nbbb\ncc\n", 10));
    editor_go(&e, 4, false);
    editor_selected_lines(&e, &from, &to);
    CHECK(from == 3 && to == 6); /* no selection: the caret's line, without its end */
    editor_select(&e, 1, 8);
    editor_selected_lines(&e, &from, &to);
    CHECK(from == 0 && to == 9);
    editor_select(&e, 7, 1); /* backwards, and ending at a line's very start: that line is not touched */
    editor_selected_lines(&e, &from, &to);
    CHECK(from == 0 && to == 6);
    editor_select_lines(&e, 1, 1);
    CHECK(e.caret == 3 && e.anchor == 3); /* a press on a line's number: the caret at its start */
    editor_select_lines(&e, 0, 1);
    CHECK(e.anchor == 0 && e.caret == 7); /* dragged down: both lines with their ends */
    editor_select_lines(&e, 2, 1);
    CHECK(e.anchor == 10 && e.caret == 3); /* dragged up from the third */
    editor_select_lines(&e, 1, 3);
    CHECK(e.anchor == 3 && e.caret == 10); /* to the last line, which has no end: the text's */
    editor_free(&e);
}

int main(void) {
    test_a_range_is_replaced_in_one_step();
    test_a_replacement_that_does_not_fit_is_refused();
    test_whole_lines();
    test_undo_and_redo();
    test_typing_is_undone_by_words();
    test_a_selection_is_replaced_in_one_step();
    test_erasing();
    test_motions();
    test_modified_follows_the_saved_state();
    test_text_that_does_not_fit_is_refused();
    test_the_history_is_bounded();
    test_the_history_bytes_are_bounded();
    return CHECKS_DONE();
}
