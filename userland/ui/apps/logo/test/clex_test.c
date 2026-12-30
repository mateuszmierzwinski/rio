/* clex: the C-like style cut into tokens, and what is no token refused. */
#include "clex.h"

#include <string.h>

#include "check.h"

static struct clex_token token[64];
static uint32_t tokens;
static enum clex_fault fault;

static bool cut(const char *text) {
    struct clex l;
    clex_begin(&l, text, strlen(text));
    tokens = 0;
    fault = CLEX_FINE;
    while (tokens < 64u) {
        if (!clex_next(&l, &token[tokens])) {
            fault = l.fault;
            return false;
        }
        if (token[tokens].kind == C_END) {
            return true;
        }
        tokens++;
    }
    return true;
}

static void test_a_statement(void) {
    CHECK(cut("move_turtle(100);") && tokens == 5);
    CHECK(token[0].kind == C_NAME && token[0].n == 11 && token[1].kind == C_OPEN && token[2].kind == C_NUMBER);
    CHECK(token[2].number == 100.0 && token[2].whole && token[3].kind == C_CLOSE && token[4].kind == C_SEMICOLON);
}

static void test_numbers_whole_and_not(void) {
    CHECK(cut("7 7.5 0.25 .5") && tokens == 4);
    CHECK(token[0].whole && !token[1].whole && token[1].number == 7.5 && token[2].number == 0.25 && token[3].number == 0.5);
}

static void test_signs_of_two_letters_are_one_token(void) {
    CHECK(cut("== != <= >= && || ++ -- += -= *= /=") && tokens == 12);
    CHECK(token[0].kind == C_EQUAL && token[1].kind == C_NOT_EQUAL && token[2].kind == C_LESS_EQUAL);
    CHECK(token[4].kind == C_AND && token[5].kind == C_OR && token[6].kind == C_INCREMENT && token[11].kind == C_DIV_ASSIGN);
    CHECK(cut("a=b<c") && tokens == 5 && token[1].kind == C_ASSIGN && token[3].kind == C_LESS);
    CHECK(cut("i<=4") && tokens == 3 && token[1].kind == C_LESS_EQUAL);
}

static void test_comments_and_includes_are_passed(void) {
    CHECK(cut("#include <stdio.h>\n// a line\nint x; /* more\n lines */ x = 1;") && tokens == 7);
    CHECK(token[0].line == 3 && token[3].line == 4);
    CHECK(cut("  #define N 4\nprint(1);") && tokens == 5);
    CHECK(cut("a # b") == false && fault == CLEX_STRAY_BYTE); /* a # in the middle of a line is no include */
}

static void test_strings(void) {
    const char *text = "print(\"hello there\");";
    CHECK(cut(text) && tokens == 5 && token[2].kind == C_STRING && token[2].n == 11);
    CHECK(memcmp(text + token[2].at, "hello there", 11) == 0);
    CHECK(cut("print(\"\");") && token[2].kind == C_STRING && token[2].n == 0);
}

static void test_what_is_no_token(void) {
    CHECK(!cut("print(\"never closed);") && fault == CLEX_OPEN_STRING);
    CHECK(!cut("print(\"two\nlines\");") && fault == CLEX_OPEN_STRING);
    CHECK(!cut("int x; /* never closed") && fault == CLEX_OPEN_COMMENT);
    CHECK(!cut("int 9lives;") && fault == CLEX_NUMBER_WITH_LETTERS);
    CHECK(!cut("int abcdefghijklmnopqrstuvwxyzabcdefghijk;") && fault == CLEX_WORD_TOO_LONG);
    CHECK(!cut("x = 1 @ 2;") && fault == CLEX_STRAY_BYTE);
    CHECK(cut("a[3] & b") && token[1].kind == C_OTHER && token[4].kind == C_OTHER); /* real C's signs: tokens, refused later */
}

static void test_nothing_is_read_past_the_length(void) {
    struct clex l;
    struct clex_token t;
    clex_begin(&l, "ab cd", 2);
    CHECK(clex_next(&l, &t) && t.kind == C_NAME && t.n == 2);
    CHECK(clex_next(&l, &t) && t.kind == C_END);
    clex_begin(&l, "/* x */", 4);
    CHECK(!clex_next(&l, &t) && l.fault == CLEX_OPEN_COMMENT);
}

int main(void) {
    RUN(test_a_statement);
    RUN(test_numbers_whole_and_not);
    RUN(test_signs_of_two_letters_are_one_token);
    RUN(test_comments_and_includes_are_passed);
    RUN(test_strings);
    RUN(test_what_is_no_token);
    RUN(test_nothing_is_read_past_the_length);
    return check_failures != 0;
}
