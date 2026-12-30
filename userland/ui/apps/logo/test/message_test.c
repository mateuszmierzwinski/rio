/* message: every mistake has a sentence a child can act on, in the style's own words. */
#include "message.h"

#include <string.h>

#include "check.h"
#include "ran.h"

static char said[MESSAGE_MAX];

static const char *of(enum logo_style style, const char *program) {
    (void)ran(style, program);
    ran_error.style = style;
    message_of(&ran_error, true, said, sizeof said);
    return said;
}

static void test_an_unknown_word_with_a_hint(void) {
    CHECK(strcmp(of(STYLE_CLASSIC, "to square fd 1 end\nsqare"), "Line 2: I don't know how to sqare. Did you mean square?") == 0);
    CHECK(strcmp(of(STYLE_CLASSIC, "xyzzy"), "Line 1: I don't know how to xyzzy.") == 0);
    CHECK(strcmp(of(STYLE_C, "turn_rigt(90);"), "Line 1: I don't know the function turn_rigt. Did you mean turn_right?") == 0);
}

static void test_a_line_to_try(void) {
    CHECK(strstr(of(STYLE_CLASSIC, "forward"), "Try: forward 50") != NULL);
    CHECK(strstr(of(STYLE_CLASSIC, "repeat 4 fd 10"), "Try: repeat 4 [fd 50 rt 90]") != NULL);
    CHECK(strstr(of(STYLE_C, "move_turtle();"), "Try: move_turtle(50);") != NULL);
    CHECK(strstr(of(STYLE_C, "turn_left 90;"), "Try: turn_left(90);") != NULL);
    CHECK(strstr(of(STYLE_C, "print(count);"), "int count = 0;") != NULL);
}

static void test_the_missing_semicolon_says_where(void) {
    CHECK(strcmp(of(STYLE_C, "move_turtle(10);\nturn_right(90)\nmove_turtle(10);"), "Line 2: A ; is missing after ).") == 0);
    CHECK(strstr(of(STYLE_C, "for (int i = 0; i < 4 i++) { }"), "A for needs two of them") != NULL);
}

static void test_the_styles_say_it_their_way(void) {
    CHECK(strstr(of(STYLE_CLASSIC, "repeat 2 [fd 1"), "A [ is never closed") != NULL);
    CHECK(strstr(of(STYLE_C, "repeat (2) { move_turtle(1);"), "A { is never closed") != NULL);
    CHECK(strstr(of(STYLE_CLASSIC, "to f f end f"), "if :size < 5 [stop]") != NULL);
    CHECK(strstr(of(STYLE_C, "void f() { f(); } f();"), "if (size < 5) { return; }") != NULL);
    CHECK(strstr(of(STYLE_CLASSIC, "print 1 / 0"), "divide by zero") != NULL);
}

static void test_every_mistake_has_a_sentence(void) {
    for (int style = 0; style < STYLES; style++) {
        for (int kind = LOGO_FINE + 1; kind < LOGO_ERRORS; kind++) {
            struct logo_error e = {.kind = (enum logo_error_kind)kind, .style = (enum logo_style)style, .line = 3};
            message_of(&e, true, said, sizeof said);
            CHECK(strncmp(said, "Line 3: ", 8) == 0 && strlen(said) > 20 && strstr(said, "{w}") == NULL);
            CHECK(strstr(said, "Something went wrong") == NULL);
        }
    }
}

static void test_lines_and_rooms(void) {
    struct logo_error e = {.kind = LOGO_E_DIVIDE_BY_ZERO, .line = 4};
    char small[12];
    message_of(&e, false, said, sizeof said);
    CHECK(strncmp(said, "I can't", 7) == 0); /* a typed line needs no line number */
    e.library = true;
    message_of(&e, false, said, sizeof said);
    CHECK(strncmp(said, "In the program, line 4: ", 24) == 0);
    message_of(&e, true, small, sizeof small);
    CHECK(strlen(small) == sizeof small - 1u); /* cut to the room, and ended */
    message_of(&e, true, small, 0);
    e.kind = LOGO_FINE;
    message_of(&e, true, said, sizeof said);
    CHECK(said[0] == '\0');
    e.kind = (enum logo_error_kind)999;
    message_of(&e, true, said, sizeof said);
    CHECK(strstr(said, "Something went wrong") != NULL);
}

static void test_a_long_word_cannot_overflow(void) {
    struct logo_error e = {.kind = LOGO_E_NO_VALUE};
    memset(e.word, 'w', sizeof e.word - 1u);
    memset(e.hint, 'h', sizeof e.hint - 1u);
    message_of(&e, true, said, sizeof said);
    CHECK(strlen(said) < MESSAGE_MAX);
}

int main(void) {
    RUN(test_an_unknown_word_with_a_hint);
    RUN(test_a_line_to_try);
    RUN(test_the_missing_semicolon_says_where);
    RUN(test_the_styles_say_it_their_way);
    RUN(test_every_mistake_has_a_sentence);
    RUN(test_lines_and_rooms);
    RUN(test_a_long_word_cannot_overflow);
    return check_failures != 0;
}
