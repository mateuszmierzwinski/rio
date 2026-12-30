/* buffer, cursor: the gap buffer against a plain array through many changes, its line index, and where a caret may stand. */
#include <stdlib.h>
#include <string.h>

#include "buffer.h"
#include "check.h"
#include "cursor.h"

/* Whether the buffer holds exactly `text`. */
static bool holds(const struct buffer *b, const char *text) {
    char out[4096];
    uint32_t n = (uint32_t)strlen(text);
    return b->length == n && n < sizeof out && buffer_copy(b, 0, n, out) == n && memcmp(out, text, n) == 0;
}

/* Whether the index is what counting the line ends of the buffer's text gives. */
static bool index_is_true(const struct buffer *b) {
    uint32_t line = 0;
    bool true_so_far = b->line[0].start == 0;
    for (uint32_t i = 0; i < b->length; i++) {
        if (buffer_byte(b, i) == '\n') {
            line++;
            true_so_far = true_so_far && line < b->lines && b->line[line].start == i + 1u;
        }
    }
    return true_so_far && b->lines == line + 1u;
}

static void test_insert_and_delete(void) {
    struct buffer b;
    CHECK(buffer_init(&b, "hello\nworld", 11));
    CHECK(holds(&b, "hello\nworld") && b.lines == 2);
    CHECK(buffer_insert(&b, 5, ", there", 7) && holds(&b, "hello, there\nworld"));
    CHECK(buffer_insert(&b, 0, "> ", 2) && holds(&b, "> hello, there\nworld"));
    CHECK(buffer_insert(&b, 1000, "!", 1) && holds(&b, "> hello, there\nworld!")); /* past the end: at the end */
    buffer_delete(&b, 0, 2);
    CHECK(holds(&b, "hello, there\nworld!"));
    buffer_delete(&b, 12, 1); /* the line end: two lines become one */
    CHECK(holds(&b, "hello, thereworld!") && b.lines == 1);
    buffer_delete(&b, 12, 1000); /* more than there is: to the end */
    CHECK(holds(&b, "hello, there"));
    buffer_delete(&b, 500, 3); /* nothing there */
    CHECK(holds(&b, "hello, there") && index_is_true(&b));
    buffer_free(&b);
}

static void test_lines_are_indexed(void) {
    struct buffer b;
    CHECK(buffer_init(&b, "one\ntwo\n\nfour", 13));
    CHECK(b.lines == 4 && index_is_true(&b));
    CHECK(buffer_line_start(&b, 1) == 4 && buffer_line_end(&b, 1) == 7);
    CHECK(buffer_line_start(&b, 2) == 8 && buffer_line_end(&b, 2) == 8); /* an empty line */
    CHECK(buffer_line_end(&b, 3) == 13);
    CHECK(buffer_line_of(&b, 0) == 0 && buffer_line_of(&b, 3) == 0 && buffer_line_of(&b, 4) == 1);
    CHECK(buffer_line_of(&b, 8) == 2 && buffer_line_of(&b, 13) == 3 && buffer_line_of(&b, 999) == 3);
    CHECK(buffer_insert(&b, 4, "a\nb\n", 4) && b.lines == 6 && index_is_true(&b));
    buffer_delete(&b, 2, 10); /* across four line ends */
    CHECK(holds(&b, "on\nfour") && b.lines == 2 && index_is_true(&b));
    buffer_free(&b);
}

static void test_an_empty_buffer_has_one_line(void) {
    struct buffer b;
    uint32_t n = 10;
    CHECK(buffer_init(&b, NULL, 0));
    CHECK(b.length == 0 && b.lines == 1 && buffer_line_end(&b, 0) == 0 && buffer_byte(&b, 0) == '\0');
    CHECK(buffer_span(&b, 0, &n) != NULL && n == 0);
    buffer_delete(&b, 0, 5);
    CHECK(b.length == 0 && b.lines == 1);
    buffer_free(&b);
}

static void test_too_long_a_text_is_refused(void) {
    struct buffer b;
    char *big = calloc(1, BUFFER_BYTES_MAX);
    CHECK(big != NULL && buffer_init(&b, "ab", 2));
    memset(big, 'x', BUFFER_BYTES_MAX);
    CHECK(!buffer_insert(&b, 1, big, BUFFER_BYTES_MAX)); /* two bytes over */
    CHECK(holds(&b, "ab") && b.lines == 1);              /* and nothing changed */
    CHECK(buffer_insert(&b, 1, big, BUFFER_BYTES_MAX - 2u) && b.length == BUFFER_BYTES_MAX);
    CHECK(!buffer_insert(&b, 0, "y", 1));
    CHECK(buffer_byte(&b, 0) == 'a' && buffer_byte(&b, BUFFER_BYTES_MAX - 1u) == 'b');
    buffer_free(&b);
    free(big);
}

static void test_a_span_is_one_run_of_memory(void) {
    struct buffer b;
    uint32_t n = 5;
    CHECK(buffer_init(&b, "hello world", 11));
    CHECK(buffer_insert(&b, 3, "XY", 2)); /* the gap is now inside "helXYlo" */
    n = 7;
    CHECK(memcmp(buffer_span(&b, 0, &n), "helXYlo", 7) == 0 && n == 7);
    n = 100;
    CHECK(memcmp(buffer_span(&b, 8, &n), "world", 5) == 0 && n == 5); /* cut to what is there */
    CHECK(holds(&b, "helXYlo world"));
    buffer_free(&b);
}

/* The lines' own words: kept with their line as lines move, `laid` zeroed where the text changed. */
static void test_line_notes_follow_their_lines(void) {
    struct buffer b;
    CHECK(buffer_init(&b, "a\nb\nc\nd", 7));
    for (uint32_t i = 0; i < b.lines; i++) {
        b.line[i].laid = 100u + i, b.line[i].carry = 200u + i;
    }
    buffer_clean(&b);
    CHECK(buffer_insert(&b, 2, "x\ny\n", 4)); /* at the start of line 1: it becomes "x", two lines follow */
    CHECK(b.lines == 6 && b.line[0].laid == 100 && b.line[1].laid == 0 && b.line[1].carry == 201);
    CHECK(b.line[2].laid == 0 && b.line[2].carry == 0 && b.line[3].laid == 0);
    CHECK(b.line[4].laid == 102 && b.line[4].carry == 202 && b.line[5].laid == 103);
    CHECK(b.dirty_from == 1 && b.dirty_to == 4);
    buffer_delete(&b, 0, 1); /* in line 0 */
    CHECK(b.dirty_from == 0 && b.dirty_to == 4 && b.line[0].laid == 0 && b.line[0].carry == 200);
    buffer_delete(&b, 7, 2); /* "c\n": line 4 joins line 5's text */
    CHECK(b.lines == 5 && b.line[4].laid == 0 && b.dirty_to == 5);
    buffer_clean(&b);
    CHECK(b.dirty_from == b.dirty_to);
    buffer_free(&b);
}

static char model[8192];
static uint32_t model_bytes;

/* One change, chosen by `seed`, made to the buffer and to the plain array alike. */
static void change_both(struct buffer *b, uint32_t seed) {
    static const char *const bits[] = {"a", "\n", "word ", "\n\n", "x\ny", "\xc5\xbc", "0123456789"};
    uint32_t n = model_bytes, at = n != 0 ? (seed >> 8) % (n + 1u) : 0, len;
    if ((seed >> 4) % 3u != 0 && n + 16u < sizeof model) {
        const char *bit = bits[(seed >> 20) % 7u];
        len = (uint32_t)strlen(bit);
        memmove(model + at + len, model + at, n - at);
        memcpy(model + at, bit, len);
        model_bytes += len;
        CHECK(buffer_insert(b, at, bit, len));
    } else {
        len = (seed >> 24) % 12u;
        len = len < n - at ? len : n - at;
        memmove(model + at, model + at + len, n - at - len);
        model_bytes -= len;
        buffer_delete(b, at, len);
    }
}

/* A few thousand changes made to the buffer and to a plain array alike: they stay the same, and the index true. */
static void test_against_a_plain_array(void) {
    static char out[8192];
    struct buffer b;
    uint32_t seed = 12345u;
    CHECK(buffer_init(&b, NULL, 0));
    model_bytes = 0;
    for (int i = 0; i < 4000; i++) {
        seed = seed * 1664525u + 1013904223u;
        change_both(&b, seed);
        if (b.length != model_bytes || !index_is_true(&b)) {
            CHECK(!"the buffer and the array differ");
            break;
        }
    }
    CHECK(buffer_copy(&b, 0, model_bytes, out) == model_bytes && memcmp(out, model, model_bytes) == 0);
    buffer_free(&b);
}

static void test_a_caret_never_stands_inside_a_character(void) {
    struct buffer b;
    CHECK(buffer_init(&b, "a\xc5\xbc\xe2\x82\xac\xf0\x9f\x99\x82\nz", 12)); /* a, z-dot, euro, emoji, LF, z */
    CHECK(cursor_next(&b, 0) == 1 && cursor_next(&b, 1) == 3 && cursor_next(&b, 3) == 6 && cursor_next(&b, 6) == 10);
    CHECK(cursor_next(&b, 10) == 11 && cursor_next(&b, 11) == 12 && cursor_next(&b, 12) == 12);
    CHECK(cursor_prev(&b, 12) == 11 && cursor_prev(&b, 10) == 6 && cursor_prev(&b, 6) == 3 && cursor_prev(&b, 3) == 1);
    CHECK(cursor_prev(&b, 1) == 0 && cursor_prev(&b, 0) == 0);
    CHECK(cursor_snap(&b, 2) == 1 && cursor_snap(&b, 8) == 6 && cursor_snap(&b, 6) == 6 && cursor_snap(&b, 99) == 12);
    CHECK(cursor_column(&b, 10) == 4 && cursor_column(&b, 12) == 1 && cursor_column(&b, 0) == 0);
    buffer_free(&b);
}

static void test_words(void) {
    struct buffer b;
    uint32_t from, to;
    CHECK(buffer_init(&b, "one  two_3, \xc5\xbc\xc3\xb3w\n(x)", 21));
    CHECK(cursor_word_right(&b, 0) == 3 && cursor_word_right(&b, 3) == 10 && cursor_word_right(&b, 10) == 17);
    CHECK(cursor_word_right(&b, 17) == 20 && cursor_word_right(&b, 20) == 21 && cursor_word_right(&b, 21) == 21);
    CHECK(cursor_word_left(&b, 21) == 19 && cursor_word_left(&b, 19) == 12 && cursor_word_left(&b, 12) == 5);
    CHECK(cursor_word_left(&b, 5) == 0 && cursor_word_left(&b, 0) == 0);
    cursor_word_at(&b, 6, &from, &to);
    CHECK(from == 5 && to == 10); /* "two_3" */
    cursor_word_at(&b, 3, &from, &to);
    CHECK(from == 3 && to == 5); /* the blanks */
    cursor_word_at(&b, 10, &from, &to);
    CHECK(from == 10 && to == 11); /* the comma alone */
    cursor_word_at(&b, 14, &from, &to);
    CHECK(from == 12 && to == 17); /* a word of letters past ASCII, asked from inside a character */
    cursor_word_at(&b, 17, &from, &to);
    CHECK(from == 17 && to == 17); /* the line's end: nothing */
    cursor_word_at(&b, 99, &from, &to);
    CHECK(from == 21 && to == 21);
    buffer_free(&b);
}

int main(void) {
    test_insert_and_delete();
    test_lines_are_indexed();
    test_an_empty_buffer_has_one_line();
    test_too_long_a_text_is_refused();
    test_a_span_is_one_run_of_memory();
    test_line_notes_follow_their_lines();
    test_against_a_plain_array();
    test_a_caret_never_stands_inside_a_character();
    test_words();
    return CHECKS_DONE();
}
