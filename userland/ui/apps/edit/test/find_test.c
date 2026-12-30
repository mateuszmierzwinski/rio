/* find, field: words found forward and back, counted and replaced, in one pass whatever they are; a box typed into. */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "field.h"
#include "find.h"
#include "keys.h"

static struct find_query query(const char *words, bool match_case) {
    struct find_query q;
    find_prepare(&q, words, (uint32_t)strlen(words), match_case);
    return q;
}

static void test_next_and_previous(void) {
    const char *text = "one two One TWO twotwo";
    uint32_t n = (uint32_t)strlen(text);
    struct find_query q = query("two", true);
    CHECK(find_next(&q, text, n, 0) == 4 && find_next(&q, text, n, 4) == 4 && find_next(&q, text, n, 5) == 16);
    CHECK(find_next(&q, text, n, 17) == 19 && find_next(&q, text, n, 20) == FIND_NONE && find_next(&q, text, n, 900) == FIND_NONE);
    CHECK(find_previous(&q, text, n, 4) == FIND_NONE && find_previous(&q, text, n, 5) == 4 && find_previous(&q, text, n, 19) == 16);
    CHECK(find_previous(&q, text, n, UINT32_MAX) == 19);
    q = query("two", false); /* capitals do not count */
    CHECK(find_next(&q, text, n, 5) == 12 && find_previous(&q, text, n, 16) == 12);
    q = query("ONE", false);
    CHECK(find_next(&q, text, n, 0) == 0 && find_next(&q, text, n, 1) == 8);
    q = query("ONE", true);
    CHECK(find_next(&q, text, n, 0) == FIND_NONE);
}

static void test_queries_that_find_nothing(void) {
    static char long_words[FIND_QUERY_MAX + 8u];
    struct find_query q = query("", true);
    CHECK(find_next(&q, "abc", 3, 0) == FIND_NONE && find_previous(&q, "abc", 3, 3) == FIND_NONE && find_count(&q, "abc", 3, 0).total == 0);
    memset(long_words, 'a', sizeof long_words - 1u);
    q = query(long_words, true); /* longer than a query may be */
    CHECK(q.n == 0 && find_next(&q, long_words, sizeof long_words - 1u, 0) == FIND_NONE);
    q = query("abc", true);
    CHECK(find_next(&q, "ab", 2, 0) == FIND_NONE && find_next(&q, "", 0, 0) == FIND_NONE); /* a text shorter than the words */
    find_prepare(&q, long_words, FIND_QUERY_MAX, true); /* exactly as long as one may be */
    CHECK(q.n == FIND_QUERY_MAX && find_next(&q, long_words, sizeof long_words - 1u, 0) == 0);
}

static void test_words_that_repeat_themselves(void) {
    const char *text = "aabaabaaabaabaab";
    uint32_t n = (uint32_t)strlen(text);
    struct find_query q = query("aabaab", true);
    struct find_tally tally;
    CHECK(find_next(&q, text, n, 0) == 0 && find_next(&q, text, n, 1) == 7 && find_next(&q, text, n, 8) == 10); /* a match may begin inside another */
    tally = find_count(&q, text, n, 7);
    CHECK(tally.total == 2 && tally.ordinal == 2); /* counted from the left without overlapping: at 0 and at 7 */
    CHECK(find_count(&q, text, n, 10).ordinal == 0 && find_count(&q, text, n, 0).ordinal == 1);
    q = query("aa", true);
    CHECK(find_count(&q, "aaaaa", 5, 2).total == 2 && find_count(&q, "aaaaa", 5, 2).ordinal == 2);
}

static void test_replace_all(void) {
    const char *text = "x cat y Cat z cat.";
    uint32_t n = (uint32_t)strlen(text);
    struct find_query q = query("cat", true);
    struct find_replaced r = find_replace_all(&q, text, n, "horse", 5, 1000);
    CHECK(!r.failed && r.count == 2 && r.from == 2 && r.to == 17 && r.n == 19 && memcmp(r.bytes, "horse y Cat z horse", 19) == 0);
    free(r.bytes);
    q = query("cat", false);
    r = find_replace_all(&q, text, n, "", 0, 1000); /* replaced by nothing */
    CHECK(r.count == 3 && r.from == 2 && r.to == 17 && r.n == 6 && memcmp(r.bytes, " y  z ", 6) == 0);
    free(r.bytes);
    r = find_replace_all(&q, "cat", 3, "", 0, 1000); /* the whole text, by nothing */
    CHECK(!r.failed && r.count == 1 && r.n == 0 && r.from == 0 && r.to == 3);
    free(r.bytes);
    q = query("dog", true);
    r = find_replace_all(&q, text, n, "horse", 5, 1000);
    CHECK(!r.failed && r.count == 0 && r.bytes == NULL); /* nothing to do */
    q = query("cat", true);
    r = find_replace_all(&q, text, n, "horse", 5, n + 3u); /* two more bytes each: one too many for the room */
    CHECK(r.failed && r.bytes == NULL && r.count == 0);
    r = find_replace_all(&q, text, n, "horse", 5, n + 4u);
    CHECK(!r.failed && r.count == 2);
    free(r.bytes);
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Four megabytes of 'a' searched for 255 'a' and a 'b': a search that starts over at every byte compares a thousand million times. */
static void test_a_hostile_search_is_one_pass(void) {
    uint32_t n = 4u << 20;
    char *text = malloc(n), words[FIND_QUERY_MAX];
    struct find_query q;
    struct find_replaced r;
    double began = seconds_now();
    CHECK(text != NULL);
    memset(text, 'a', n);
    memset(words, 'a', sizeof words);
    words[sizeof words - 1u] = 'b';
    find_prepare(&q, words, sizeof words, true);
    CHECK(find_next(&q, text, n, 0) == FIND_NONE && find_previous(&q, text, n, n) == FIND_NONE && find_count(&q, text, n, 0).total == 0);
    find_prepare(&q, "a", 1, true);
    CHECK(find_count(&q, text, n, n - 1u).ordinal == n && find_previous(&q, text, n, n) == n - 1u); /* four million matches */
    r = find_replace_all(&q, text, n, "bc", 2, 2u * n);
    CHECK(!r.failed && r.count == n && r.n == 2u * n && r.bytes[0] == 'b' && r.bytes[2u * n - 1u] == 'c');
    free(r.bytes);
    CHECK(seconds_now() - began < 5.0);
    free(text);
}

static void test_a_box_is_typed_into(void) {
    struct field f;
    field_set(&f, "", 0);
    CHECK(f.n == 0 && f.caret == 0 && f.text[0] == '\0');
    CHECK(field_key(&f, 'a') == FIELD_CHANGED && field_key(&f, 'c') == FIELD_CHANGED && strcmp(f.text, "ac") == 0);
    CHECK(field_key(&f, KEY_LEFT) == FIELD_MOVED && field_key(&f, 'b') == FIELD_CHANGED && strcmp(f.text, "abc") == 0 && f.caret == 2);
    CHECK(field_key(&f, KEY_HOME) == FIELD_MOVED && field_key(&f, KEY_HOME) == FIELD_AS_IT_WAS && field_key(&f, KEY_LEFT) == FIELD_AS_IT_WAS);
    CHECK(field_key(&f, KEY_BACKSPACE) == FIELD_AS_IT_WAS && field_key(&f, KEY_DELETE) == FIELD_CHANGED && strcmp(f.text, "bc") == 0);
    CHECK(field_key(&f, KEY_END) == FIELD_MOVED && field_key(&f, KEY_DELETE) == FIELD_AS_IT_WAS && field_key(&f, KEY_RIGHT) == FIELD_AS_IT_WAS);
    CHECK(field_key(&f, KEY_BACKSPACE) == FIELD_CHANGED && strcmp(f.text, "b") == 0 && f.n == 1 && f.caret == 1);
    CHECK(field_key(&f, KEY_UP) == FIELD_AS_IT_WAS && field_key(&f, KEY_RETURN) == FIELD_AS_IT_WAS && field_key(&f, KEY_SHIFT_L) == FIELD_AS_IT_WAS);
    CHECK(field_key(&f, 0xf3u) == FIELD_CHANGED && f.n == 3 && field_key(&f, KEY_LEFT) == FIELD_MOVED && f.caret == 1); /* over a character of two bytes */
    CHECK(field_key(&f, KEY_DELETE) == FIELD_CHANGED && strcmp(f.text, "b") == 0);
}

static void test_a_box_takes_one_line_that_fits(void) {
    struct field f;
    static char much[2u * FIELD_BYTES];
    field_set(&f, "first\nsecond", 12);
    CHECK(strcmp(f.text, "first") == 0 && f.caret == 5); /* a selection's first line */
    CHECK(!field_insert(&f, "\tx", 2) && field_insert(&f, " one\rtwo", 8) && strcmp(f.text, "first one") == 0); /* up to a control character */
    memset(much, 'x', sizeof much);
    CHECK(!field_insert(&f, much, FIELD_BYTES) && strcmp(f.text, "first one") == 0); /* what does not fit is not taken in part */
    field_set(&f, much, sizeof much);
    CHECK(f.n == FIELD_BYTES - 1u && f.text[f.n] == '\0' && !field_insert(&f, "y", 1) && field_key(&f, 'y') == FIELD_AS_IT_WAS);
    memcpy(much + FIELD_BYTES - 2u, "\xc5\xbc", 2); /* a character that the room would cut in two is left out whole */
    field_set(&f, much, sizeof much);
    CHECK(f.n == FIELD_BYTES - 2u && f.text[f.n] == '\0');
}

int main(void) {
    test_next_and_previous();
    test_queries_that_find_nothing();
    test_words_that_repeat_themselves();
    test_replace_all();
    test_a_hostile_search_is_one_pass();
    test_a_box_is_typed_into();
    test_a_box_takes_one_line_that_fits();
    return CHECKS_DONE();
}
