/* marks: making marks, the bounds, taking back and doing again, erasing, moving, and what a point touches. */
#include "marks.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define RED 0xffff0000u

static struct marks *list; /* too large for a stack: from the heap */

static struct geom_point at(int32_t x, int32_t y) {
    return (struct geom_point){x, y};
}

/* A finished line of `kind` from a to b on the list; whether it was kept. */
static bool line(enum mark_kind kind, struct geom_point a, struct geom_point b) {
    return marks_begin(list, kind, RED, 4, a) && (marks_extend(list, b), marks_finish(list));
}

static bool label(const char *words, struct geom_point where, int32_t width, int32_t height) {
    bool typed = marks_begin(list, MARK_LABEL, RED, 20, where) && marks_type(list, words);
    marks_measure(list, width, height);
    return typed && marks_finish(list);
}

static void test_a_stroke_is_made(void) {
    marks_init(list);
    CHECK(marks_begin(list, MARK_PEN, RED, 6, at(10, 10)) && marks_open(list) != NULL && list->count == 0);
    CHECK(marks_extend(list, at(20, 10)) && marks_extend(list, at(20, 30)));
    CHECK(!marks_extend(list, at(20, 30))); /* the same point twice running is one */
    CHECK(marks_finish(list) && list->count == 1 && marks_open(list) == NULL);
    CHECK(list->mark[0].points == 3 && list->mark[0].colour == RED && list->mark[0].size == 6);
    marks_free(list);
}

static void test_nothing_is_made_without_a_beginning(void) {
    marks_init(list);
    CHECK(!marks_extend(list, at(1, 1)) && !marks_finish(list) && !marks_type(list, "a") && !marks_untype(list));
    CHECK(marks_begin(list, MARK_BOX, RED, 2, at(1, 1)) && !marks_begin(list, MARK_PEN, RED, 2, at(5, 5))); /* one at a time */
    CHECK(!marks_finish(list) && list->count == 0); /* a box of one point is nothing */
    CHECK(marks_begin(list, MARK_ARROW, RED, 2, at(1, 1)));
    marks_abandon(list);
    CHECK(marks_open(list) == NULL && list->count == 0 && !marks_can_undo(list));
    marks_free(list);
}

static void test_a_stroke_stops_at_its_bound(void) {
    marks_init(list);
    CHECK(marks_begin(list, MARK_HIGHLIGHT, RED, 20, at(0, 0)));
    for (int32_t i = 1; i < (int32_t)MARK_POINTS_MAX; i++) {
        CHECK(marks_extend(list, at(i, i % 7)));
    }
    CHECK(list->mark[0].points == MARK_POINTS_MAX);
    CHECK(!marks_extend(list, at(-5, -5)) && list->mark[0].points == MARK_POINTS_MAX);
    CHECK(marks_finish(list));
    marks_free(list);
}

static void test_the_list_stops_at_its_bound(void) {
    marks_init(list);
    for (uint32_t i = 0; i < MARKS_MAX; i++) {
        CHECK(line(MARK_ARROW, at(0, (int32_t)i), at(50, (int32_t)i)));
    }
    CHECK(list->count == MARKS_MAX && !marks_begin(list, MARK_PEN, RED, 2, at(1, 1)) && marks_open(list) == NULL);
    CHECK(marks_undo(list) && list->count == MARKS_MAX - 1u && line(MARK_BOX, at(1, 1), at(9, 9)));
    marks_free(list);
}

static void test_a_label_is_typed(void) {
    marks_init(list);
    CHECK(marks_begin(list, MARK_LABEL, RED, 20, at(40, 40)));
    CHECK(marks_type(list, "na") && marks_type(list, "\u00efve") && strcmp(marks_open(list)->text, "na\u00efve") == 0);
    CHECK(marks_untype(list) && marks_untype(list) && marks_untype(list) && strcmp(marks_open(list)->text, "na") == 0);
    marks_measure(list, 30, 25);
    CHECK(marks_finish(list) && list->mark[0].b.x == 30 && list->mark[0].b.y == 25);
    marks_free(list);
}

static void test_a_label_stops_at_its_bound(void) {
    char long_text[MARK_TEXT_MAX + 8];
    marks_init(list);
    memset(long_text, 'x', sizeof long_text - 1u);
    long_text[sizeof long_text - 1u] = '\0';
    CHECK(marks_begin(list, MARK_LABEL, RED, 20, at(0, 0)) && !marks_type(list, long_text) && marks_open(list)->text[0] == '\0');
    long_text[MARK_TEXT_MAX - 1u] = '\0';
    CHECK(marks_type(list, long_text) && strlen(marks_open(list)->text) == MARK_TEXT_MAX - 1u);
    CHECK(!marks_type(list, "y") && !marks_type(list, "") && !marks_type(list, NULL));
    marks_abandon(list);
    CHECK(marks_begin(list, MARK_LABEL, RED, 20, at(0, 0)) && !marks_untype(list) && !marks_finish(list)); /* no words: nothing */
    marks_free(list);
}

static void test_steps_are_taken_back_and_done_again(void) {
    marks_init(list);
    CHECK(!marks_undo(list) && !marks_redo(list));
    CHECK(line(MARK_ARROW, at(0, 0), at(50, 0)) && line(MARK_BOX, at(10, 10), at(40, 40)) && marks_erase(list, 0));
    CHECK(marks_undo(list) && !list->mark[0].erased && marks_undo(list) && list->count == 1 && marks_undo(list) && list->count == 0);
    CHECK(!marks_undo(list) && marks_can_redo(list));
    CHECK(marks_redo(list) && marks_redo(list) && marks_redo(list) && list->count == 2 && list->mark[0].erased && !marks_redo(list));
    CHECK(marks_undo(list) && marks_undo(list) && line(MARK_PEN, at(5, 5), at(6, 6)));
    CHECK(!marks_can_redo(list) && list->count == 2 && list->mark[1].kind == MARK_PEN); /* a new step forgets those taken back */
    CHECK(marks_begin(list, MARK_PEN, RED, 2, at(1, 1)) && !marks_undo(list) && !marks_redo(list)); /* not with a mark open */
    marks_free(list);
}

static void test_the_oldest_steps_are_forgotten(void) {
    uint32_t undone = 0;
    marks_init(list);
    CHECK(line(MARK_ARROW, at(0, 0), at(50, 0)));
    for (uint32_t i = 0; i < MARKS_STEPS_MAX; i++) {
        CHECK(marks_drop(list, 0, 1, 0));
    }
    CHECK(list->done == MARKS_STEPS_MAX && list->steps == MARKS_STEPS_MAX);
    while (marks_undo(list)) {
        undone++;
    }
    CHECK(undone == MARKS_STEPS_MAX && list->count == 1); /* the step that added the arrow was the one forgotten */
    marks_free(list);
}

static void test_erasing(void) {
    marks_init(list);
    CHECK(line(MARK_ARROW, at(0, 0), at(50, 0)) && marks_erase(list, 0) && list->mark[0].erased);
    CHECK(!marks_erase(list, 0) && !marks_erase(list, 1) && !marks_erase(list, MARK_NONE) && !marks_erase(list, 100000));
    CHECK(marks_hit(list, at(25, 0), 2) == MARK_NONE); /* hidden: not touched */
    marks_free(list);
}

static void test_moving(void) {
    marks_init(list);
    CHECK(label("here", at(100, 100), 60, 25));
    CHECK(marks_drag(list, 0, 5, 5) && marks_drag(list, 0, 10, -25) && marks_drop(list, 0, 15, -20));
    CHECK(list->mark[0].a.x == 115 && list->mark[0].a.y == 80 && list->mark[0].b.x == 60); /* its size stays */
    CHECK(marks_undo(list) && list->mark[0].a.x == 100 && list->mark[0].a.y == 100);
    CHECK(marks_redo(list) && list->mark[0].a.x == 115 && list->mark[0].a.y == 80);
    CHECK(!marks_drop(list, 0, 0, 0) && !marks_drag(list, 7, 1, 1) && !marks_drop(list, -1, 1, 1));
    marks_free(list);
}

static void test_what_a_point_touches(void) {
    marks_init(list);
    CHECK(line(MARK_ARROW, at(0, 0), at(100, 0)) && line(MARK_BOX, at(200, 200), at(300, 300)) && label("hi", at(400, 400), 50, 20));
    CHECK(line(MARK_PEN, at(500, 10), at(500, 60)));
    CHECK(marks_hit(list, at(50, 3), 2) == 0 && marks_hit(list, at(50, 9), 2) == MARK_NONE);
    CHECK(marks_hit(list, at(200, 250), 2) == 1 && marks_hit(list, at(250, 300), 2) == 1);
    CHECK(marks_hit(list, at(250, 250), 2) == MARK_NONE); /* a box's inside is not the box */
    CHECK(marks_hit(list, at(420, 410), 0) == 2 && marks_label_at(list, at(420, 410)) == 2);
    CHECK(marks_hit(list, at(500, 40), 1) == 3 && marks_hit(list, at(500, 70), 1) == MARK_NONE);
    CHECK(marks_label_at(list, at(50, 0)) == MARK_NONE && marks_label_at(list, at(451, 410)) == MARK_NONE);
    CHECK(line(MARK_ARROW, at(400, 410), at(450, 410)) && marks_hit(list, at(420, 410), 0) == 4); /* the topmost wins */
    CHECK(marks_label_at(list, at(420, 410)) == 2);
    marks_free(list);
}

int main(void) {
    list = malloc(sizeof *list);
    if (list == NULL) {
        return 1;
    }
    RUN(test_a_stroke_is_made);
    RUN(test_nothing_is_made_without_a_beginning);
    RUN(test_a_stroke_stops_at_its_bound);
    RUN(test_the_list_stops_at_its_bound);
    RUN(test_a_label_is_typed);
    RUN(test_a_label_stops_at_its_bound);
    RUN(test_steps_are_taken_back_and_done_again);
    RUN(test_the_oldest_steps_are_forgotten);
    RUN(test_erasing);
    RUN(test_moving);
    RUN(test_what_a_point_touches);
    free(list);
    return check_failures != 0;
}
