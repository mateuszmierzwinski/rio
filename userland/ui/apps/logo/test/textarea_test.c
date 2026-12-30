/* textarea: the editor's text and caret, and what keys do to them. */
#include "textarea.h"

#include <string.h>

#include "check.h"
#include "keys.h"

static struct textarea area;

static void set(const char *text) {
    textarea_set(&area, text, (uint32_t)strlen(text));
}

static void type(const char *text) {
    for (; *text != '\0'; text++) {
        (void)textarea_key(&area, *text == '\n' ? KEY_RETURN : (uint32_t)(unsigned char)*text, 5);
    }
}

static void test_typing_lines(void) {
    uint32_t column;
    set("");
    type("to square\n  repeat 4\nend");
    CHECK(strcmp(area.text, "to square\n  repeat 4\n  end") == 0); /* Return keeps the indent of the line before */
    CHECK(textarea_lines(&area) == 3 && textarea_caret_line(&area, &column) == 2 && column == 5 && area.modified);
}

static void test_erasing(void) {
    set("ab\ncd");
    textarea_place(&area, 1, 0);
    CHECK(textarea_key(&area, KEY_BACKSPACE, 5) == TEXTAREA_CHANGED && strcmp(area.text, "abcd") == 0); /* lines joined */
    CHECK(textarea_key(&area, KEY_DELETE, 5) == TEXTAREA_CHANGED && strcmp(area.text, "abd") == 0);
    textarea_place(&area, 0, 0);
    CHECK(textarea_key(&area, KEY_BACKSPACE, 5) == TEXTAREA_AS_IT_WAS);
    textarea_place(&area, 0, 99);
    CHECK(textarea_key(&area, KEY_DELETE, 5) == TEXTAREA_AS_IT_WAS);
}

static void test_moving(void) {
    uint32_t column;
    set("a long line\nab\nthe third line");
    textarea_place(&area, 0, 8);
    CHECK(textarea_key(&area, KEY_DOWN, 5) == TEXTAREA_MOVED && textarea_caret_line(&area, &column) == 1 && column == 2);
    CHECK(textarea_key(&area, KEY_DOWN, 5) == TEXTAREA_MOVED && textarea_caret_line(&area, &column) == 2 && column == 8); /* the column is remembered */
    CHECK(textarea_key(&area, KEY_DOWN, 5) == TEXTAREA_AS_IT_WAS);
    CHECK(textarea_key(&area, KEY_HOME, 5) == TEXTAREA_MOVED && textarea_caret_line(&area, &column) == 2 && column == 0);
    CHECK(textarea_key(&area, KEY_END, 5) == TEXTAREA_MOVED && column == 0 && textarea_caret_line(&area, &column) == 2 && column == 14);
    CHECK(textarea_key(&area, KEY_PAGE_UP, 5) == TEXTAREA_MOVED && textarea_caret_line(&area, &column) == 0);
    CHECK(textarea_key(&area, KEY_LEFT, 5) == TEXTAREA_MOVED && textarea_key(&area, KEY_RIGHT, 5) == TEXTAREA_MOVED);
}

static void test_characters_of_several_bytes(void) {
    uint32_t column;
    set("\u00e9\u00e8\u00eaw");
    textarea_place(&area, 0, 2);
    CHECK(area.caret == 4 && textarea_caret_line(&area, &column) == 0 && column == 2);
    CHECK(textarea_key(&area, KEY_BACKSPACE, 5) == TEXTAREA_CHANGED && strcmp(area.text, "\u00e9\u00eaw") == 0);
    CHECK(textarea_key(&area, KEY_RIGHT, 5) == TEXTAREA_MOVED && area.caret == 4);
}

static void test_lines_by_number(void) {
    uint32_t bytes;
    set("one\n\nthree");
    CHECK(textarea_line_at(&area, 0, &bytes) == 0 && bytes == 3);
    CHECK(textarea_line_at(&area, 1, &bytes) == 4 && bytes == 0);
    CHECK(textarea_line_at(&area, 2, &bytes) == 5 && bytes == 5);
    CHECK(textarea_line_at(&area, 3, &bytes) == area.n && bytes == 0); /* past the last */
    set("");
    CHECK(textarea_lines(&area) == 1);
}

static void test_the_view_follows_the_caret(void) {
    set("1\n2\n3\n4\n5\n6\n7\n8");
    textarea_place(&area, 7, 0);
    textarea_follow(&area, 3);
    CHECK(area.top == 5);
    textarea_place(&area, 1, 0);
    textarea_follow(&area, 3);
    CHECK(area.top == 1);
}

static void test_bounds(void) {
    static char big[TEXTAREA_BYTES + 100u];
    memset(big, 'x', sizeof big - 1u);
    textarea_set(&area, big, sizeof big - 1u);
    CHECK(area.n == TEXTAREA_BYTES && area.text[area.n] == '\0');
    CHECK(!textarea_insert(&area, "y", 1) && area.n == TEXTAREA_BYTES); /* full: not taken */
    CHECK(textarea_key(&area, 'y', 5) == TEXTAREA_AS_IT_WAS);
    set("ab");
    CHECK(!textarea_insert(&area, "a\0b", 3) && !textarea_insert(&area, "", 0)); /* no NUL, and nothing is nothing */
    textarea_set(&area, "ab\0cd", 5);
    CHECK(area.n == 2);
}

int main(void) {
    RUN(test_typing_lines);
    RUN(test_erasing);
    RUN(test_moving);
    RUN(test_characters_of_several_bytes);
    RUN(test_lines_by_number);
    RUN(test_the_view_follows_the_caret);
    RUN(test_bounds);
    return check_failures != 0;
}
