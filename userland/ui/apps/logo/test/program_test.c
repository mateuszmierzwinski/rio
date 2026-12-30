/* program: classic Logo compiled and run: every command, the forms, taught
 * words with inputs and recursion, values under names, arithmetic; and
 * every mistake of form found before anything runs. */
#include "program.h"

#include "check.h"
#include "ran.h"

#define FAILS(text, what) (ran_classic(text) == (what))

static void test_moving_and_turning(void) {
    CHECK(ran_classic("forward 100") == LOGO_FINE && turtle_at(0, 100) && ran_turtle.segments == 1);
    CHECK(ran_classic("fd 50 bk 20") == LOGO_FINE && turtle_at(0, 30));
    CHECK(ran_classic("rt 90 fd 40") == LOGO_FINE && turtle_at(40, 0) && ran_turtle.heading == 90.0);
    CHECK(ran_classic("left 90 forward 40") == LOGO_FINE && turtle_at(-40, 0) && ran_turtle.heading == 270.0);
    CHECK(ran_classic("FD 10 Rt 90 fD 10") == LOGO_FINE && turtle_at(10, 10)); /* any case */
}

static void test_the_pen(void) {
    CHECK(ran_classic("pu fd 50 pd fd 50") == LOGO_FINE && ran_turtle.segments == 1 && ran_segments[0].y1 == 50.0f);
    CHECK(ran_classic("penup forward 10 pendown") == LOGO_FINE && ran_turtle.segments == 0 && ran_turtle.pen_down);
    CHECK(ran_classic("setpensize 5 fd 10") == LOGO_FINE && ran_segments[0].size == 5);
    CHECK(ran_classic("setpc \"red fd 10 setpc 1 fd 10 setpc [10 20 30] fd 10") == LOGO_FINE);
    CHECK(ran_segments[0].colour == 0xd93a2bu && ran_segments[1].colour == 0x1f5fd0u && ran_segments[2].colour == 0x0a141eu);
    CHECK(FAILS("setpc \"sky", LOGO_E_BAD_COLOUR) && FAILS("setpc 16", LOGO_E_BAD_COLOUR) && FAILS("setpc [1 2]", LOGO_E_BAD_COLOUR));
    CHECK(FAILS("setpc [1 2 300]", LOGO_E_BAD_COLOUR) && FAILS("setpc -1", LOGO_E_BAD_COLOUR));
}

static void test_places(void) {
    CHECK(ran_classic("setxy 30 -40") == LOGO_FINE && turtle_at(30, -40) && ran_turtle.segments == 1);
    CHECK(ran_classic("seth 180 fd 10") == LOGO_FINE && turtle_at(0, -10));
    CHECK(ran_classic("fd 50 rt 37 home") == LOGO_FINE && turtle_at(0, 0) && ran_turtle.heading == 0.0);
    CHECK(ran_classic("fd 50 rt 90 cs") == LOGO_FINE && turtle_at(0, 0) && ran_turtle.segments == 0 && ran_turtle.wiped == 1);
    CHECK(ran_classic("fd 50 clean") == LOGO_FINE && turtle_at(0, 50) && ran_turtle.segments == 0);
    CHECK(ran_classic("ht") == LOGO_FINE && !ran_turtle.shown && ran_classic("ht st") == LOGO_FINE && ran_turtle.shown);
    CHECK(ran_classic("repeat 4 [fd 10 rt 90] fill") == LOGO_FINE && ran_segments[4].mark == MARK_FILL);
    CHECK(prints(STYLE_CLASSIC, "setxy 3 4 rt 90 print xcor print ycor print heading", "3\n4\n90\n"));
}

static void test_repeat_and_repcount(void) {
    CHECK(ran_classic("repeat 4 [fd 100 rt 90]") == LOGO_FINE && turtle_at(0, 0) && ran_turtle.segments == 4);
    CHECK(prints(STYLE_CLASSIC, "repeat 3 [print repcount]", "1\n2\n3\n"));
    CHECK(prints(STYLE_CLASSIC, "repeat 2 [repeat 2 [print repcount * 10]] print repcount", "10\n20\n10\n20\n0\n"));
    CHECK(prints(STYLE_CLASSIC, "repeat 0 [print 1] repeat -3 [print 2] print 3", "3\n"));
}

static void test_if_and_ifelse(void) {
    CHECK(prints(STYLE_CLASSIC, "if 1 < 2 [print \"yes] if 2 < 1 [print \"no]", "yes\n"));
    CHECK(prints(STYLE_CLASSIC, "ifelse 5 > 3 [print \"big] [print \"small] ifelse 5 = 3 [print \"same] [print \"other]", "big\nother\n"));
    CHECK(prints(STYLE_CLASSIC, "if \"red = \"RED [print 1]", "1\n"));
}

static void test_arithmetic(void) {
    CHECK(prints(STYLE_CLASSIC, "print 2 + 3 * 4 print (2 + 3) * 4 print 10 - 4 - 3 print 7 / 2", "14\n20\n3\n3.5\n"));
    CHECK(prints(STYLE_CLASSIC, "print -5 + 2 print 3 * -2 print - (1 + 1)", "-3\n-6\n-2\n"));
    CHECK(prints(STYLE_CLASSIC, "print sqrt 16 print sin 90 print cos 0 print sin 30", "4\n1\n1\n0.5\n"));
    CHECK(ran_classic("setxy 10 -5") == LOGO_FINE && turtle_at(10, -5)); /* a minus with a space before only: a new value */
    CHECK(prints(STYLE_CLASSIC, "print 10 - 5 print 10-5", "5\n5\n"));
    CHECK(ran_classic("make \"r random 10 if :r < 0 [print \"low] if :r > 9 [print \"high]") == LOGO_FINE && ran_printed[0] == '\0');
    CHECK(prints(STYLE_CLASSIC, "print random 1 print random 0", "0\n0\n"));
}

static void test_values_under_names(void) {
    CHECK(prints(STYLE_CLASSIC, "make \"size 10 print :size make \"size :size + 5 print :SIZE", "10\n15\n"));
    CHECK(prints(STYLE_CLASSIC, "make \"word \"hello print :word print [two words]", "hello\ntwo words\n"));
    CHECK(FAILS("print :nothing", LOGO_E_NO_VALUE) && strcmp(ran_error.word, "nothing") == 0);
}

static void test_taught_words(void) {
    CHECK(ran_classic("to square :size repeat 4 [fd :size rt 90] end square 50") == LOGO_FINE && ran_turtle.segments == 4);
    CHECK(ran_classic("to box :w :h repeat 2 [fd :h rt 90 fd :w rt 90] end\nbox 30 60") == LOGO_FINE && ran_segments[1].x2 == 30.0f);
    CHECK(prints(STYLE_CLASSIC, "to double :n output :n * 2 end print double 21 print double double 2", "42\n8\n"));
    CHECK(prints(STYLE_CLASSIC, "to f :n if :n > 2 [print \"big stop] print \"small end f 1 f 5", "small\nbig\n"));
    CHECK(prints(STYLE_CLASSIC, "to later print 5 end\nlater", "5\n"));
    CHECK(prints(STYLE_CLASSIC, "first 3\nto first :n print :n end", "3\n")); /* taught further down: known all the same */
}

static void test_recursion(void) {
    CHECK(prints(STYLE_CLASSIC, "to fact :n if :n < 2 [output 1] output :n * fact :n - 1 end print fact 10", "3628800\n"));
    CHECK(ran_classic("to tree :s if :s < 10 [stop] fd :s lt 30 tree :s * 0.7 rt 60 tree :s * 0.7 lt 30 bk :s end tree 80") == LOGO_FINE);
    CHECK(turtle_at(0, 0) && ran_turtle.segments > 60 && ran_program.proc[0].calls_itself && ran_program.proc[0].called);
}

static void test_scoping(void) {
    CHECK(prints(STYLE_CLASSIC, "make \"n 1 to show :n print :n end show 5 print :n", "5\n1\n")); /* an input hides the shared name */
    CHECK(prints(STYLE_CLASSIC, "to bump make \"count :count + 1 end make \"count 0 bump bump print :count", "2\n"));
    CHECK(prints(STYLE_CLASSIC, "to grow :n make \"n :n + 1 print :n end make \"n 10 grow 1 print :n", "2\n10\n"));
    CHECK(prints(STYLE_CLASSIC, "to down :n if :n = 0 [stop] down :n - 1 print :n end down 3", "1\n2\n3\n")); /* each call its own input */
}

static void test_values_outlive_a_line(void) {
    CHECK(ran_classic("make \"keep 7") == LOGO_FINE);
    CHECK(ran_more(STYLE_CLASSIC, NULL, "print :keep fd :keep") == LOGO_FINE && strcmp(ran_printed, "7\n") == 0 && turtle_at(0, 7));
    CHECK(ran_more(STYLE_CLASSIC, "print 99 to tri repeat 3 [fd 10 rt 120] end print 98", "tri print :keep") == LOGO_FINE);
    CHECK(strcmp(ran_printed, "7\n") == 0 && ran_turtle.segments == 4); /* of the library only what it teaches ran */
}

static void test_mistakes_of_form(void) {
    CHECK(FAILS("sqare 5", LOGO_E_UNKNOWN_WORD) && strcmp(ran_error.word, "sqare") == 0 && ran_error.hint[0] == '\0');
    CHECK(FAILS("to square fd 1 end sqare", LOGO_E_UNKNOWN_WORD) && strcmp(ran_error.hint, "square") == 0);
    CHECK(FAILS("forwrd 10", LOGO_E_UNKNOWN_WORD) && strcmp(ran_error.hint, "forward") == 0);
    CHECK(FAILS("fd", LOGO_E_MISSING_INPUT) && strcmp(ran_error.word, "fd") == 0 && FAILS("fd 10 +", LOGO_E_MISSING_INPUT));
    CHECK(FAILS("fd 10 20", LOGO_E_UNUSED_VALUE) && FAILS("5", LOGO_E_UNUSED_VALUE) && FAILS("random 5", LOGO_E_UNUSED_VALUE));
    CHECK(FAILS("fd rt 90", LOGO_E_NO_VALUE_FROM) && strcmp(ran_error.word, "rt") == 0);
    CHECK(FAILS("repeat 4 fd 10", LOGO_E_MISSING_OPEN) && FAILS("repeat 4 [fd 10", LOGO_E_MISSING_CLOSE));
    CHECK(FAILS("fd 10 ]", LOGO_E_STRAY_CLOSE) && FAILS("print (1 + 2", LOGO_E_MISSING_PAREN));
    CHECK(FAILS("make size 10", LOGO_E_MAKE_NAME) && FAILS("stop", LOGO_E_STOP_OUTSIDE) && FAILS("output 5", LOGO_E_STOP_OUTSIDE));
    CHECK(FAILS("fd 12abc", LOGO_E_NUMBER_WITH_LETTERS) && FAILS("fd 10 @", LOGO_E_STRAY_BYTE));
}

static void test_mistakes_of_teaching(void) {
    CHECK(FAILS("to", LOGO_E_TO_NO_NAME) && FAILS("to 5 end", LOGO_E_TO_NO_NAME));
    CHECK(FAILS("to forward fd 1 end", LOGO_E_TO_TAKEN) && FAILS("to a end to a end", LOGO_E_TO_TWICE));
    CHECK(FAILS("to a fd 1", LOGO_E_MISSING_END) && strcmp(ran_error.word, "a") == 0 && FAILS("end", LOGO_E_STRAY_END));
    CHECK(FAILS("repeat 2 [to a end]", LOGO_E_TO_INSIDE) && FAILS("to a to b end end", LOGO_E_TO_INSIDE));
    CHECK(FAILS("to a :p1 :p2 :p3 :p4 :p5 :p6 :p7 :p8 :p9 end", LOGO_E_TOO_MANY_PARAMS));
    CHECK(FAILS("to noout fd 1 end print noout", LOGO_E_NO_OUTPUT) && strcmp(ran_error.word, "noout") == 0);
}

static void test_a_mistake_says_its_line(void) {
    CHECK(FAILS("fd 10\nrt 90\nfdd 10", LOGO_E_UNKNOWN_WORD) && ran_error.line == 3 && !ran_error.library);
    CHECK(ran_classic("") == LOGO_FINE);
    CHECK(ran_more(STYLE_CLASSIC, "to a\n fdd 1\nend", "a") == LOGO_E_UNKNOWN_WORD && ran_error.line == 2 && ran_error.library);
    CHECK(FAILS("fd 10\nprint 1 / 0", LOGO_E_DIVIDE_BY_ZERO) && ran_error.line == 2);
}

static void test_what_a_program_is_made_with(void) {
    CHECK(ran_classic("repeat 2 [fd 1]") == LOGO_FINE && ran_program.facts == FACT_LOOP);
    CHECK(ran_classic("make \"a 1 if :a = 1 [fd 1]") == LOGO_FINE && ran_program.facts == (FACT_VALUE | FACT_CHOICE));
    CHECK(ran_classic("to sq fd 1 end") == LOGO_FINE && !ran_program.proc[0].called && logo_proc_find(&ran_program, "SQ", 2) == 0);
    CHECK(logo_proc_find(&ran_program, "nope", 4) == -1);
}

int main(void) {
    RUN(test_moving_and_turning);
    RUN(test_the_pen);
    RUN(test_places);
    RUN(test_repeat_and_repcount);
    RUN(test_if_and_ifelse);
    RUN(test_arithmetic);
    RUN(test_values_under_names);
    RUN(test_taught_words);
    RUN(test_recursion);
    RUN(test_scoping);
    RUN(test_values_outlive_a_line);
    RUN(test_mistakes_of_form);
    RUN(test_mistakes_of_teaching);
    RUN(test_a_mistake_says_its_line);
    RUN(test_what_a_program_is_made_with);
    return check_failures != 0;
}
