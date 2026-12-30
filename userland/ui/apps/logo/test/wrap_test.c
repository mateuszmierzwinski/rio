/* wrap: a text broken at its spaces into lines that fit, with no font (seven pixels a character). */
#include "wrap.h"

#include <string.h>

#include "check.h"

static struct wrap_line line[8];

static bool is(const char *text, uint32_t i, const char *expected) {
    return line[i].n == strlen(expected) && memcmp(text + line[i].at, expected, line[i].n) == 0;
}

static void test_breaks_at_spaces(void) {
    const char *text = "the turtle draws a line";
    CHECK(wrap_text(NULL, 13.0f, text, 10 * WRAP_FIXED, line, 8) == 3);
    CHECK(is(text, 0, "the turtle") && is(text, 1, "draws a") && is(text, 2, "line"));
}

static void test_a_line_feed_begins_a_line_and_keeps_its_indent(void) {
    const char *text = "type\n  fd 50\nnow";
    CHECK(wrap_text(NULL, 13.0f, text, 200, line, 8) == 3);
    CHECK(is(text, 0, "type") && is(text, 1, "  fd 50") && is(text, 2, "now"));
    CHECK(wrap_text(NULL, 13.0f, "a\n\nb", 200, line, 8) == 3 && line[1].n == 0);
}

static void test_a_word_wider_than_the_width_is_cut(void) {
    const char *text = "abcdefghij";
    CHECK(wrap_text(NULL, 13.0f, text, 4 * WRAP_FIXED, line, 8) == 3);
    CHECK(is(text, 0, "abcd") && is(text, 1, "efgh") && is(text, 2, "ij"));
    CHECK(wrap_text(NULL, 13.0f, "abc", 0, line, 8) == 3); /* no width at all: a character a line, and an end */
}

static void test_no_more_lines_than_room(void) {
    CHECK(wrap_text(NULL, 13.0f, "a b c d e f g h i j", WRAP_FIXED, line, 3) == 3);
    CHECK(wrap_text(NULL, 13.0f, "", 100, line, 8) == 0);
    CHECK(wrap_text(NULL, 13.0f, "abc", 100, line, 0) == 0);
}

static void test_width(void) {
    CHECK(wrap_width(NULL, 13.0f, "abc", 3) == 3 * WRAP_FIXED);
    CHECK(wrap_width(NULL, 13.0f, "\u03b1b", 3) == 2 * WRAP_FIXED); /* characters, not bytes */
    CHECK(wrap_width(NULL, 13.0f, "", 0) == 0);
}

int main(void) {
    RUN(test_breaks_at_spaces);
    RUN(test_a_line_feed_begins_a_line_and_keeps_its_indent);
    RUN(test_a_word_wider_than_the_width_is_cut);
    RUN(test_no_more_lines_than_room);
    RUN(test_width);
    return check_failures != 0;
}
