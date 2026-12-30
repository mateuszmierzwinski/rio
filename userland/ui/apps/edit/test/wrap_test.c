/* wrap: a line broken into rows at blanks, a word longer than a row, empty lines, tabs, hanging rows, and the way between x and a position. */
#include <stdbool.h>
#include <string.h>

#include "check.h"
#include "wrap.h"

/* Every character ten pixels wide, however many bytes it is. */
static float ten_each(void *ctx, const char *text, uint32_t at, uint32_t bytes) {
    (void)ctx, (void)text, (void)at, (void)bytes;
    return 10.0f;
}

static struct wrap_text line(const char *text, float width) {
    return (struct wrap_text){.text = text, .n = (uint32_t)strlen(text), .width = width, .tab = 40.0f, .measure = ten_each};
}

/* Whether row `i` of the rows is exactly `words`. */
static bool row_is(const struct wrap_text *t, const struct wrap_row *row, uint32_t i, const char *words) {
    uint32_t n = row[i].end - row[i].start;
    return n == strlen(words) && memcmp(t->text + row[i].start, words, n) == 0;
}

static void test_a_line_that_fits_is_one_row(void) {
    struct wrap_text t = line("hello", 100.0f);
    struct wrap_row row[4];
    CHECK(wrap_rows(&t, row, 4) == 1 && row_is(&t, row, 0, "hello"));
    t = line("exactly 10", 100.0f);
    CHECK(wrap_rows(&t, row, 4) == 1);
}

static void test_an_empty_line_is_one_empty_row(void) {
    struct wrap_text t = line("", 100.0f);
    struct wrap_row row[2] = {{9, 9}, {9, 9}};
    CHECK(wrap_rows(&t, row, 2) == 1 && row[0].start == 0 && row[0].end == 0);
    CHECK(wrap_x(&t, row[0], 0) == 0.0f && wrap_at(&t, row[0], 50.0f) == 0);
}

static void test_rows_break_after_blanks(void) {
    struct wrap_text t = line("the quick brown fox", 100.0f);
    struct wrap_row row[4];
    CHECK(wrap_rows(&t, row, 4) == 2);
    CHECK(row_is(&t, row, 0, "the quick ") && row_is(&t, row, 1, "brown fox")); /* the space after "quick" hangs at the edge */
    t = line("aaaa bbbbb cc", 100.0f); /* "aaaa bbbbb" fills the row; its space hangs, "cc" goes on */
    CHECK(wrap_rows(&t, row, 4) == 2 && row_is(&t, row, 0, "aaaa bbbbb ") && row_is(&t, row, 1, "cc"));
}

static void test_a_word_longer_than_a_row_is_cut(void) {
    struct wrap_text t = line("abcdefghijklmnopqrstuvwxy", 100.0f);
    struct wrap_row row[4];
    CHECK(wrap_rows(&t, row, 4) == 3);
    CHECK(row_is(&t, row, 0, "abcdefghij") && row_is(&t, row, 1, "klmnopqrst") && row_is(&t, row, 2, "uvwxy"));
    t = line("ab abcdefghijklmno", 100.0f); /* the long word starts a row of its own first */
    CHECK(wrap_rows(&t, row, 4) == 3 && row_is(&t, row, 0, "ab ") && row_is(&t, row, 1, "abcdefghij") && row_is(&t, row, 2, "klmno"));
}

static void test_a_row_narrower_than_a_character(void) {
    struct wrap_text t = line("abc", 4.0f);
    struct wrap_row row[4];
    CHECK(wrap_rows(&t, row, 4) == 3 && row_is(&t, row, 0, "a") && row_is(&t, row, 2, "c")); /* each has a row: none is lost */
    t = line("abc", 0.0f);
    CHECK(wrap_rows(&t, row, 4) == 3);
    t = line("abc", -5.0f);
    CHECK(wrap_rows(&t, row, 4) == 3);
}

static void test_more_rows_than_room_are_counted(void) {
    struct wrap_text t = line("aaaaaaaaaabbbbbbbbbbccccccccccdddddddddd", 100.0f);
    struct wrap_row row[2] = {{0, 0}, {0, 0}}, guard = {77, 77};
    CHECK(wrap_rows(&t, row, 2) == 4 && row_is(&t, row, 1, "bbbbbbbbbb"));
    CHECK(wrap_rows(&t, &guard, 0) == 4 && guard.start == 77); /* no room: nothing written */
}

static void test_tabs_go_to_their_stops(void) {
    struct wrap_text t = line("a\tb\t\tc", 1000.0f);
    struct wrap_row row[2];
    uint32_t bytes = 0;
    CHECK(wrap_rows(&t, row, 2) == 1);
    CHECK(wrap_x(&t, row[0], 1) == 10.0f && wrap_x(&t, row[0], 2) == 40.0f);  /* the tab ends at the first stop */
    CHECK(wrap_x(&t, row[0], 3) == 50.0f && wrap_x(&t, row[0], 4) == 80.0f && wrap_x(&t, row[0], 5) == 120.0f);
    CHECK(wrap_advance(&t, 1, 40.0f, &bytes) == 80.0f && bytes == 1); /* a tab at a stop goes a whole stop on */
    t.tab = 0.0f; /* no stops: a tab is a character like another */
    CHECK(wrap_x(&t, row[0], 2) == 20.0f);
    t = line("aaaaaaaa\tbbbb", 100.0f); /* the tab would end at 120: it starts the next row */
    CHECK(wrap_rows(&t, row, 2) == 2 && row_is(&t, row, 0, "aaaaaaaa") && row_is(&t, row, 1, "\tbbbb"));
}

static void test_rows_after_the_first_hang(void) {
    struct wrap_text t = line("- item one two three", 100.0f);
    struct wrap_row row[4];
    t.indent = 20.0f;
    CHECK(wrap_rows(&t, row, 4) == 3);
    CHECK(row_is(&t, row, 0, "- item one ") && row_is(&t, row, 1, "two ") && row_is(&t, row, 2, "three"));
    CHECK(wrap_row_x(&t, row[0]) == 0.0f && wrap_row_x(&t, row[1]) == 20.0f);
    CHECK(wrap_x(&t, row[1], row[1].start + 3u) == 50.0f);
}

static void test_characters_of_several_bytes_stay_whole(void) {
    struct wrap_text t = line("\xc5\xbc\xc3\xb3\xc5\x82w \xe2\x82\xac\xe2\x82\xac\xe2\x82\xac\xe2\x82\xac", 40.0f);
    struct wrap_row row[4];
    CHECK(wrap_rows(&t, row, 4) == 2);
    CHECK(row[0].end == 8 && row[1].start == 8 && row[1].end == 20); /* four characters and the hanging space; four more */
    CHECK(wrap_at(&t, row[1], 14.0f) == 8 + 3 && wrap_at(&t, row[1], 16.0f) == 8 + 6); /* never inside a character */
}

static void test_x_and_position(void) {
    struct wrap_text t = line("abcdef", 1000.0f);
    struct wrap_row row[1];
    CHECK(wrap_rows(&t, row, 1) == 1);
    CHECK(wrap_x(&t, row[0], 0) == 0.0f && wrap_x(&t, row[0], 3) == 30.0f && wrap_x(&t, row[0], 6) == 60.0f);
    CHECK(wrap_x(&t, row[0], 99) == 60.0f); /* past the row's end: its end */
    CHECK(wrap_at(&t, row[0], -50.0f) == 0 && wrap_at(&t, row[0], 4.0f) == 0 && wrap_at(&t, row[0], 6.0f) == 1);
    CHECK(wrap_at(&t, row[0], 34.9f) == 3 && wrap_at(&t, row[0], 35.0f) == 4 && wrap_at(&t, row[0], 900.0f) == 6);
}

int main(void) {
    test_a_line_that_fits_is_one_row();
    test_an_empty_line_is_one_empty_row();
    test_rows_break_after_blanks();
    test_a_word_longer_than_a_row_is_cut();
    test_a_row_narrower_than_a_character();
    test_more_rows_than_room_are_counted();
    test_tabs_go_to_their_stops();
    test_rows_after_the_first_hang();
    test_characters_of_several_bytes_stay_whole();
    test_x_and_position();
    return CHECKS_DONE();
}
