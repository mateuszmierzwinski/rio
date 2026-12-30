/* lex: classic Logo cut into tokens, and what is no token refused. */
#include "lex.h"

#include <string.h>

#include "check.h"

static struct lex_token token[64];
static uint32_t tokens;
static enum lex_fault fault;

/* A text's tokens into `token`, its end excluded. False when the text is refused. */
static bool cut(const char *text) {
    struct lex l;
    lex_begin(&l, text, strlen(text));
    tokens = 0;
    fault = LEX_FINE;
    while (tokens < 64u) {
        if (!lex_next(&l, &token[tokens])) {
            fault = l.fault;
            return false;
        }
        if (token[tokens].kind == LEX_END) {
            return true;
        }
        tokens++;
    }
    return true;
}

static bool is(uint32_t i, enum lex_kind kind, const char *text, const char *letters) {
    return token[i].kind == kind && token[i].n == strlen(letters) && memcmp(text + token[i].at, letters, token[i].n) == 0;
}

static void test_words_numbers_and_marks(void) {
    const char *text = "repeat 4 [fd 50.5 rt :angle] make \"size 10";
    CHECK(cut(text) && tokens == 11);
    CHECK(is(0, LEX_WORD, text, "repeat") && token[1].kind == LEX_NUMBER && token[1].number == 4.0);
    CHECK(token[2].kind == LEX_OPEN_LIST && is(3, LEX_WORD, text, "fd") && token[4].number == 50.5);
    CHECK(is(6, LEX_NAME, text, "angle") && token[7].kind == LEX_CLOSE_LIST && is(9, LEX_QUOTED, text, "size"));
}

static void test_signs(void) {
    CHECK(cut("( ) + - * / < > =") && tokens == 9);
    CHECK(token[0].kind == LEX_OPEN && token[1].kind == LEX_CLOSE && token[2].kind == LEX_PLUS && token[3].kind == LEX_MINUS);
    CHECK(token[4].kind == LEX_STAR && token[5].kind == LEX_SLASH && token[6].kind == LEX_LESS && token[8].kind == LEX_EQUAL);
}

static void test_lines_and_comments(void) {
    CHECK(cut("fd 10 ; walk\nrt 90\n\nbk 5") && tokens == 6);
    CHECK(token[0].line == 1 && token[2].line == 2 && token[4].line == 4);
    CHECK(cut("; nothing but a comment") && tokens == 0);
    CHECK(cut("") && tokens == 0 && cut("   \n\t ") && tokens == 0);
}

static void test_spaces_around_a_minus(void) {
    CHECK(cut("10 - 5") && token[1].space_before && token[1].space_after);
    CHECK(cut("10 -5") && token[1].space_before && !token[1].space_after);
    CHECK(cut("10-5") && !token[1].space_before && !token[1].space_after);
}

static void test_what_is_no_token(void) {
    CHECK(!cut("fd 12abc") && fault == LEX_NUMBER_WITH_LETTERS);
    CHECK(!cut("fd 10 # 5") && fault == LEX_STRAY_BYTE);
    CHECK(!cut("fd {") && fault == LEX_STRAY_BYTE);
    CHECK(!cut("abcdefghijklmnopqrstuvwxyzabcdefghijk") && fault == LEX_WORD_TOO_LONG && token[tokens].n == LEX_WORD_MAX);
    CHECK(cut("abcdefghijklmnopqrstuvwxyzabcdef") && tokens == 1); /* exactly the longest word */
}

static void test_nothing_is_read_past_the_length(void) {
    struct lex l;
    struct lex_token t;
    lex_begin(&l, "fd 100 garbage", 5);
    CHECK(lex_next(&l, &t) && t.kind == LEX_WORD);
    CHECK(lex_next(&l, &t) && t.kind == LEX_NUMBER && t.number == 10.0);
    CHECK(lex_next(&l, &t) && t.kind == LEX_END);
}

int main(void) {
    RUN(test_words_numbers_and_marks);
    RUN(test_signs);
    RUN(test_lines_and_comments);
    RUN(test_spaces_around_a_minus);
    RUN(test_what_is_no_token);
    RUN(test_nothing_is_read_past_the_length);
    return check_failures != 0;
}
