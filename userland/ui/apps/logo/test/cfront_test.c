/* cfront: the C-like style compiled and run: the turtle's functions, loops
 * with break and continue, if and else, whole and other numbers, functions
 * with inputs, values and recursion, main; and its mistakes by name. */
#include <stdio.h>

#include "check.h"
#include "message.h"
#include "program.h"
#include "ran.h"

#define FAILS(text, what) (ran_c(text) == (what))

static void test_the_turtles_functions(void) {
    CHECK(ran_c("move_turtle(100);") == LOGO_FINE && turtle_at(0, 100));
    CHECK(ran_c("forward(50); move_back(20); back(10);") == LOGO_FINE && turtle_at(0, 20));
    CHECK(ran_c("turn_right(90); move_turtle(40); turn_left(90); move_turtle(5);") == LOGO_FINE && turtle_at(40, 5));
    CHECK(ran_c("pen_up(); move_turtle(50); pen_down(); move_turtle(50);") == LOGO_FINE && ran_turtle.segments == 1);
    CHECK(ran_c("move_turtle(9); turn_right(33); go_home();") == LOGO_FINE && turtle_at(0, 0) && ran_turtle.heading == 0.0);
    CHECK(ran_c("move_turtle(9); clear_screen();") == LOGO_FINE && ran_turtle.segments == 0);
    CHECK(ran_c("hide_turtle();") == LOGO_FINE && !ran_turtle.shown && ran_c("hide_turtle(); show_turtle();") == LOGO_FINE && ran_turtle.shown);
    CHECK(ran_c("set_position(30, -40); set_heading(180); move_turtle(10);") == LOGO_FINE && turtle_at(30, -50));
    CHECK(ran_c("set_pen_size(4); set_pen_color(RED); move_turtle(1); set_pen_color(255, 128, 0); move_turtle(1);") == LOGO_FINE);
    CHECK(ran_segments[0].size == 4 && ran_segments[0].colour == 0xd93a2bu && ran_segments[1].colour == 0xff8000u);
    CHECK(ran_c("set_pen_color(3); wait(0);") == LOGO_FINE && ran_turtle.colour == 0x1fb5c9u);
    CHECK(prints(STYLE_C, "print(sqrt(16)); print(sin(90)); print(cos(0)); print(random(1)); print(\"hello there\");", "4\n1\n1\n0\nhello there\n"));
}

static void test_for(void) {
    CHECK(ran_c("for (int i = 0; i < 4; i++) { move_turtle(100); turn_right(90); }") == LOGO_FINE && ran_turtle.segments == 4);
    CHECK(prints(STYLE_C, "for (int i = 0; i < 6; i += 2) { print(i); }", "0\n2\n4\n"));
    CHECK(prints(STYLE_C, "for (int i = 3; i > 0; i--) print(i);", "3\n2\n1\n"));
    CHECK(prints(STYLE_C, "int i; for (i = 0; i != 2; ++i) { } print(i);", "2\n"));
    CHECK(prints(STYLE_C, "int n = 0; for (;;) { n++; if (n == 3) { break; } } print(n);", "3\n"));
    CHECK(prints(STYLE_C, "for (int i = 0; i < 5; i++) { if (i % 2 == 0) { continue; } print(i); }", "1\n3\n"));
}

static void test_while_and_repeat(void) {
    CHECK(prints(STYLE_C, "int n = 1; while (n < 20) { n *= 2; } print(n);", "32\n"));
    CHECK(prints(STYLE_C, "int n = 0; while (1) { n++; if (n > 4) break; if (n < 3) continue; print(n); }", "3\n4\n"));
    CHECK(prints(STYLE_C, "repeat (3) { print(repcount()); }", "1\n2\n3\n"));
    CHECK(prints(STYLE_C, "repeat (3) { repeat (5) { break; } print(repcount()); }", "1\n2\n3\n")); /* a break leaves the inner loop only */
    CHECK(prints(STYLE_C, "repeat (4) { if (repcount() == 2) { continue; } if (repcount() == 4) { break; } print(repcount()); } print(9);", "1\n3\n9\n"));
    CHECK(prints(STYLE_C, "repeat (0) { print(1); } print(2);", "2\n"));
}

static void test_if_else(void) {
    const char *grade = "int n = %d; if (n > 10) { print(\"big\"); } else if (n > 5) { print(\"middle\"); } else { print(\"small\"); }";
    char text[160];
    snprintf(text, sizeof text, grade, 20);
    CHECK(prints(STYLE_C, text, "big\n"));
    snprintf(text, sizeof text, grade, 7);
    CHECK(prints(STYLE_C, text, "middle\n"));
    snprintf(text, sizeof text, grade, 1);
    CHECK(prints(STYLE_C, text, "small\n"));
}

static void test_signs_and_their_order(void) {
    CHECK(prints(STYLE_C, "print(2 + 3 * 4); print((2 + 3) * 4); print(10 - 4 - 3); print(-3 + 5); print(7 % 3);", "14\n20\n3\n2\n1\n"));
    CHECK(prints(STYLE_C, "print(1 < 2); print(2 <= 2); print(3 > 4); print(4 >= 5); print(1 == 1); print(1 != 1);", "1\n1\n0\n0\n1\n0\n"));
    CHECK(prints(STYLE_C, "print(1 && 0); print(1 || 0); print(!0); print(!5); print(2 && 3); print(0 || 0);", "0\n1\n1\n0\n1\n0\n"));
    CHECK(prints(STYLE_C, "print(1 + 1 == 2 && 2 * 2 == 4); print(1 < 2 || 1 / 0);", "1\n1\n")); /* the right side is not worked out */
    CHECK(prints(STYLE_C, "print(0 && 1 / 0); print(true); print(false);", "0\n1\n0\n"));
}

static void test_whole_numbers_and_others(void) {
    CHECK(prints(STYLE_C, "print(7 / 2); print(7.0 / 2); print(7 / 2.0); print(-7 / 2);", "3\n3.5\n3.5\n-3\n"));
    CHECK(prints(STYLE_C, "int k = 3.9; print(k); float f = 3.9; print(f); double d = 1; d /= 2; print(d);", "3\n3.9\n0.5\n"));
    CHECK(prints(STYLE_C, "int a = 7; a /= 2; print(a); int b = 5; b = b * 1.5; print(b); float c = 7; print(c / 2);", "3\n7\n3.5\n"));
    CHECK(prints(STYLE_C, "int a = 1, b = 2, c; print(a + b + c); a += 4; a -= 1; a *= 3; print(a); a++; a--; --a; print(a);", "3\n12\n11\n"));
    CHECK(prints(STYLE_C, "int n = 7; print(360 / n); print(360.0 / n > 51);", "51\n1\n"));
}

static void test_functions(void) {
    CHECK(ran_c("void square(int size) { for (int i = 0; i < 4; i++) { move_turtle(size); turn_right(90); } } square(50);") == LOGO_FINE);
    CHECK(ran_turtle.segments == 4 && ran_segments[0].y2 == 50.0f);
    CHECK(prints(STYLE_C, "int twice(int n) { return n * 2; } print(twice(21)); print(twice(twice(2)));", "42\n8\n"));
    CHECK(prints(STYLE_C, "float half(float x) { return x / 2; } int whole(float x) { return x; } print(half(5)); print(whole(2.9));", "2.5\n2\n"));
    CHECK(prints(STYLE_C, "void say(int a, float b) { print(a); print(b); } say(1.9, 1.9);", "1\n1.9\n")); /* an int input is a whole number */
    CHECK(prints(STYLE_C, "void f(void) { print(1); return; print(2); } f();", "1\n"));
    CHECK(prints(STYLE_C, "later(3);\nvoid later(int n) { print(n); }", "3\n")); /* written further down: known all the same */
    CHECK(prints(STYLE_C, "int fact(int n) { if (n < 2) { return 1; } return n * fact(n - 1); } print(fact(10));", "3628800\n"));
}

static void test_values_and_where_they_are_seen(void) {
    CHECK(prints(STYLE_C, "int n = 1; void show(int n) { print(n); } show(5); print(n);", "5\n1\n"));
    CHECK(prints(STYLE_C, "int count = 0; void bump() { count++; } bump(); bump(); print(count);", "2\n"));
    CHECK(prints(STYLE_C, "void f() { int a = 1; { int a = 2; print(a); } print(a); } f();", "2\n1\n"));
    CHECK(prints(STYLE_C, "void down(int n) { if (n == 0) { return; } int mine = n; down(n - 1); print(mine); } down(3);", "1\n2\n3\n"));
    CHECK(FAILS("void f() { { int inner = 1; } print(inner); } f();", LOGO_E_UNKNOWN_NAME));
}

static void test_main(void) {
    CHECK(prints(STYLE_C, "#include <stdio.h>\nint main() { print(1); return 0; }", "1\n"));
    CHECK(prints(STYLE_C, "void main() { print(1); }\nprint(0);", "0\n1\n")); /* what stands outside runs first */
    CHECK(prints(STYLE_C, "void main() { print(1); }\nmain();", "1\n"));  /* called by the program: not once more */
    CHECK(prints(STYLE_C, "print(5);", "5\n"));                           /* no main needed */
}

static void test_a_line_after_the_program(void) {
    const char *library = "int size = 30;\nvoid square(int s) { repeat (4) { move_turtle(s); turn_right(90); } }\nprint(77);\nint main() { print(88); }";
    CHECK(ran_c("int kept = 7;") == LOGO_FINE);
    CHECK(ran_more(STYLE_C, NULL, "print(kept);") == LOGO_FINE && strcmp(ran_printed, "7\n") == 0);
    CHECK(ran_more(STYLE_C, library, "square(size); print(kept);") == LOGO_FINE && strcmp(ran_printed, "7\n") == 0);
    CHECK(ran_turtle.segments == 4 && ran_segments[0].y2 == 30.0f); /* the functions and the values declared outside them, and nothing else */
}

static void test_mistakes_by_name(void) {
    CHECK(FAILS("move_turtle(100)\nturn_right(90);", LOGO_E_MISSING_SEMICOLON) && ran_error.line == 1);
    CHECK(FAILS("int x = 5\nprint(x);", LOGO_E_MISSING_SEMICOLON) && ran_error.line == 1 && strcmp(ran_error.word, "5") == 0);
    CHECK(FAILS("for (int i = 0; i < 4 i++) { }", LOGO_E_MISSING_SEMICOLON) && strcmp(ran_error.word, "for") == 0);
    CHECK(FAILS("move_turtle(100;", LOGO_E_MISSING_PAREN) && FAILS("print((1 + 2);", LOGO_E_MISSING_PAREN));
    CHECK(FAILS("if (1) { print(1);", LOGO_E_MISSING_CLOSE) && FAILS("print(1); }", LOGO_E_STRAY_CLOSE));
    CHECK(FAILS("move_turtl(5);", LOGO_E_UNKNOWN_WORD) && strcmp(ran_error.hint, "move_turtle") == 0);
    CHECK(FAILS("void square() { } sqare();", LOGO_E_UNKNOWN_WORD) && strcmp(ran_error.hint, "square") == 0);
    CHECK(FAILS("int size = 5; print(sise);", LOGO_E_UNKNOWN_NAME) && strcmp(ran_error.hint, "size") == 0);
    CHECK(FAILS("print(y);", LOGO_E_UNKNOWN_NAME) && ran_error.hint[0] == '\0');
    CHECK(FAILS("move_turtle 100;", LOGO_E_MISSING_OPEN) && FAILS("move_turtle();", LOGO_E_WRONG_COUNT));
    CHECK(FAILS("move_turtle(1, 2);", LOGO_E_WRONG_COUNT) && FAILS("void f(int a) { } f();", LOGO_E_WRONG_COUNT));
    CHECK(FAILS("break;", LOGO_E_BREAK_OUTSIDE) && FAILS("continue;", LOGO_E_BREAK_OUTSIDE) && FAILS("return;", LOGO_E_STOP_OUTSIDE));
    CHECK(FAILS("int x = move_turtle(5);", LOGO_E_NO_VALUE_FROM) && FAILS("void f() { } print(f());", LOGO_E_NO_VALUE_FROM));
    CHECK(FAILS("random(5);", LOGO_E_UNUSED_VALUE) && FAILS("int x = 1; x;", LOGO_E_UNUSED_VALUE) && FAILS("else { }", LOGO_E_UNEXPECTED));
    CHECK(FAILS("int f() { } print(f());", LOGO_E_NO_OUTPUT) && FAILS("void move_turtle() { }", LOGO_E_TO_TAKEN));
    CHECK(FAILS("void f() { } void f() { }", LOGO_E_TO_TWICE) && FAILS("void f() { void g() { } }", LOGO_E_TO_INSIDE));
}

static void test_what_of_c_is_not_there(void) {
    CHECK(FAILS("int a[3];", LOGO_E_NOT_IN_THIS_C) && FAILS("int *p;", LOGO_E_NOT_IN_THIS_C) && FAILS("char c;", LOGO_E_NOT_IN_THIS_C));
    CHECK(FAILS("do { } while (1);", LOGO_E_NOT_IN_THIS_C) && FAILS("switch (1) { }", LOGO_E_NOT_IN_THIS_C));
    CHECK(FAILS("struct point { int x; };", LOGO_E_NOT_IN_THIS_C) && FAILS("print(1 ? 2 : 3);", LOGO_E_NOT_IN_THIS_C));
    CHECK(FAILS("print(\"open);", LOGO_E_OPEN_STRING) && FAILS("/* open", LOGO_E_OPEN_COMMENT));
}

static void test_a_single_equals_in_a_condition_is_a_hint(void) {
    char said[MESSAGE_MAX];
    CHECK(ran_c("int i = 3; if (i = 3) { print(1); } if (i = 4) { print(2); }") == LOGO_FINE && strcmp(ran_printed, "1\n") == 0);
    logo_program_reset(&ran_program);
    CHECK(logo_compile_c(&ran_program, NULL, "int i = 3;\nwhile (i = 4) { }", &ran_error) && ran_error.kind == LOGO_W_ASSIGN_IN_CONDITION);
    CHECK(ran_error.line == 2);
    message_of(&ran_error, true, said, sizeof said);
    CHECK(strstr(said, "==") != NULL);
}

static void test_what_a_program_is_made_with(void) {
    CHECK(ran_c("for (int i = 0; i < 2; i++) { }") == LOGO_FINE && ran_program.facts == (FACT_LOOP | FACT_VALUE));
    CHECK(ran_c("while (0) { }") == LOGO_FINE && ran_program.facts == (FACT_LOOP | FACT_WHILE));
    CHECK(ran_c("repeat (2) { if (1) { } }") == LOGO_FINE && ran_program.facts == (FACT_LOOP | FACT_CHOICE));
    CHECK(ran_c("void t(float s) { if (s < 5) { return; } t(s / 2); } t(20);") == LOGO_FINE);
    CHECK(ran_program.proc[0].called && ran_program.proc[0].calls_itself && ran_program.proc[0].params == 1);
}

int main(void) {
    RUN(test_the_turtles_functions);
    RUN(test_for);
    RUN(test_while_and_repeat);
    RUN(test_if_else);
    RUN(test_signs_and_their_order);
    RUN(test_whole_numbers_and_others);
    RUN(test_functions);
    RUN(test_values_and_where_they_are_seen);
    RUN(test_main);
    RUN(test_a_line_after_the_program);
    RUN(test_mistakes_by_name);
    RUN(test_what_of_c_is_not_there);
    RUN(test_a_single_equals_in_a_condition_is_a_hint);
    RUN(test_what_a_program_is_made_with);
    return check_failures != 0;
}
