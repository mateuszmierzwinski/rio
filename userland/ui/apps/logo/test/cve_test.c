/* The adversarial cases (CLAUDE.md Rule 25). rio-logo is an interpreter for
 * programs written by children, with an editor, a file it keeps its stars
 * in, and a folder it saves into. What reaches it from outside is the text
 * of a program (typed, pasted, or opened from any file), the keys, the
 * progress file, and whatever stands in the save folder. The classes that
 * have bitten interpreters, teaching environments and editors elsewhere,
 * each tried here, against BOTH front ends where a program is involved:
 *
 *   - denial of service by a program that never ends: endless loops,
 *     endless recursion, endless printing, an endless picture (script
 *     engines' missing-budget class);
 *   - stack exhaustion in a recursive-descent parser by deep nesting
 *     (brackets, round brackets, signs, blocks: the class of many JSON,
 *     XML and expression parsers);
 *   - table and buffer overflow by too much of something: text, tokens,
 *     a word's length, taught words, inputs, names, numbers, kept words,
 *     compiled steps, values kept at run time;
 *   - numbers that are none: division by zero, roots of less than nothing,
 *     overflow to infinity, NaN reaching a coordinate or a loop count,
 *     absurd distances (integer and float conversion bugs of drawing code);
 *   - memory safety under garbage input: both compilers fuzzed with random
 *     bytes and with random soups of their own tokens, and what compiles is
 *     run under a small budget;
 *   - a hostile configuration file (the stars): oversized, binary, numbers
 *     out of range, a link, a directory in its place;
 *   - writing through or over what is in the output folder: a symbolic
 *     link planted under the name, path traversal in a name, a file that
 *     exists (the editors' and screenshot tools' link-following class);
 *   - unbounded input from the keyboard growing memory without end: the
 *     editor, the command line and its history, the log.
 *
 * Built with the address sanitizer or not, nothing here may read or write
 * out of bounds, hang or crash; every case also states what must come out. */
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app.h"
#include "check.h"
#include "cmdline.h"
#include "fieldview.h"
#include "figure.h"
#include "keys.h"
#include "layout.h"
#include "lessons.h"
#include "logbook.h"
#include "message.h"
#include "progress.h"
#include "ran.h"
#include "store.h"
#include "taskcheck.h"
#include "textarea.h"
#include "wrap.h"

static char big[LOGO_TEXT_MAX * 4u], second[LOGO_TEXT_MAX * 4u];
static char folder[STORE_PATH - 128u];

/* `piece` written `times` times into `big`, with `before` first and `after` last. */
static const char *built(const char *before, const char *piece, uint32_t times, const char *after) {
    size_t n = (size_t)snprintf(big, sizeof big, "%s", before), m = strlen(piece);
    for (uint32_t i = 0; i < times && n + m + strlen(after) + 1u < sizeof big; i++) {
        memcpy(big + n, piece, m);
        n += m;
    }
    snprintf(big + n, sizeof big - n, "%s", after);
    return big;
}

/* The same into the other buffer, for a test that needs two texts at once. */
static const char *built_too(const char *before, const char *piece, uint32_t times, const char *after) {
    (void)built(before, piece, times, after);
    memcpy(second, big, sizeof second);
    return second;
}

/* ── programs that never end ─────────────────────────────────────────── */

static void test_endless_loops_meet_the_budget(void) {
    CHECK(ran_classic("repeat 999999999 [repeat 999999999 [repeat 999999999 [make \"a 1]]]") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_classic("to a b end to b a end to go repeat 2 [fd 1 bk 1] go2 end to go2 go end repeat 99999999 [fd 1 bk 1 rt 0]") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_c("while (1) { }") == LOGO_E_TOO_MANY_STEPS && ran_c("for (;;) { }") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_c("int i = 0; while (i < 10) { i--; }") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_c("for (int i = 0; i < 10; i++) { i--; }") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_c("repeat (1000000000) { repeat (1000000000) { continue; } }") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_c("while (1) { while (1) { break; } }") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_machine.steps <= LOGO_STEPS_MAX + 1u);
}

static void test_a_slice_never_runs_past_its_steps(void) {
    logo_program_reset(&ran_program);
    turtle_begin(&ran_turtle, ran_segments, TURTLE_SEGMENTS_MAX);
    logo_machine_begin(&ran_machine, &ran_program, &ran_turtle, 1u);
    CHECK(logo_compile_c(&ran_program, NULL, "while (1) { move_turtle(1); move_back(1); }", &ran_error));
    logo_start(&ran_machine);
    for (uint32_t slice = 0; slice < 500u; slice++) {
        uint32_t before = ran_machine.steps;
        CHECK(logo_run(&ran_machine, 100u, false) == LOGO_PAUSED && ran_machine.steps - before == 100u);
    }
}

static void test_endless_recursion_meets_the_depth_bound(void) {
    CHECK(ran_classic("to f f end f") == LOGO_E_TOO_DEEP && ran_classic("to f :a :b :c f :a + 1 :b :c end f 1 2 3") == LOGO_E_TOO_DEEP);
    CHECK(ran_classic("to a b end to b a end a") == LOGO_E_TOO_DEEP);
    CHECK(ran_classic("to f :n output f :n + 1 end print f 1") == LOGO_E_TOO_DEEP);
    CHECK(ran_c("void f() { f(); } f();") == LOGO_E_TOO_DEEP && ran_c("int f(int n) { return f(n) + f(n); } print(f(1));") == LOGO_E_TOO_DEEP);
    CHECK(ran_c("void main() { main(); }") == LOGO_E_TOO_DEEP);
    CHECK(ran_machine.frames <= LOGO_FRAMES_MAX);
}

static void test_values_kept_while_running_are_bounded(void) {
    /* 200 calls deep, each with 8 inputs and 24 values of its own, is more than the machine keeps: said, not overrun. */
    const char *greedy = built("void f(int a, int b, int c, int d, int e, int g, int h, int i) { ", "{ int x = 1; int y = 2; int z = 3; } ", 1,
                               "int v1; int v2; int v3; int v4; int v5; int v6; int v7; int v8; int v9; int v10; int v11; int v12; int v13; "
                               "int v14; int v15; int v16; int v17; int v18; int v19; int v20; int v21; f(a, b, c, d, e, g, h, i); } f(1,2,3,4,5,6,7,8);");
    enum logo_error_kind ended = ran_c(greedy);
    CHECK(ended == LOGO_E_TOO_MUCH_KEPT || ended == LOGO_E_TOO_DEEP);
    CHECK(ran_machine.values <= LOGO_VALUES_MAX);
    CHECK(ran_c(built("void f() { ", "int v; ", LOGO_LOCALS_MAX + 1u, "} f();")) == LOGO_E_TOO_MANY_NAMES);
    CHECK(ran_classic(built("", "repeat 2 [", (uint32_t)LOGO_NEST_MAX - 1u, "fd 1 ]]]]]]]]]]]]]]]]]]]]]]]")) == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_machine.loops <= LOGO_LOOPS_MAX);
}

static void test_endless_printing_and_an_endless_picture(void) {
    CHECK(ran_classic("repeat 99999999 [print [the same words again and again and again and again and again]]") == LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_machine.out_n < LOGO_OUT_MAX);
    CHECK(ran_c("while (1) { print(\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"); }") ==
          LOGO_E_TOO_MANY_STEPS);
    CHECK(ran_classic("repeat 99999999 [fd 3 rt 7]") == LOGO_E_TOO_MANY_LINES && ran_turtle.segments == TURTLE_SEGMENTS_MAX);
    CHECK(ran_c("while (1) { move_turtle(random(50)); turn_right(random(360)); fill(); }") == LOGO_E_TOO_MANY_LINES);
    CHECK(ran_turtle.segments == TURTLE_SEGMENTS_MAX && fabs(ran_turtle.x) <= TURTLE_REACH && fabs(ran_turtle.y) <= TURTLE_REACH);
}

/* ── too much of something ───────────────────────────────────────────── */

static void test_a_text_too_long(void) {
    memset(big, ' ', LOGO_TEXT_MAX + 1u);
    big[LOGO_TEXT_MAX + 1u] = '\0';
    CHECK(ran_classic(big) == LOGO_E_TEXT_TOO_LONG && ran_c(big) == LOGO_E_TEXT_TOO_LONG && ran_program.steps == 0);
    big[LOGO_TEXT_MAX] = '\0';
    CHECK(ran_classic(big) == LOGO_FINE && ran_c(big) == LOGO_FINE); /* exactly the longest: taken */
    CHECK(ran_more(STYLE_CLASSIC, built("", "fd 1 ", 4000, ""), "fd 1") == LOGO_E_TEXT_TOO_LONG); /* the library is bounded as well */
    CHECK(ran_more(STYLE_C, built("", "int x; ", 4000, ""), "print(1);") == LOGO_E_TEXT_TOO_LONG);
}

static void test_too_many_tokens(void) {
    CHECK(ran_classic(built("", "( ", 8100, "")) != LOGO_FINE);
    CHECK(ran_more(STYLE_CLASSIC, built_too("to a ", "1 ", 8000, "end"), built("", "1 ", 8000, "")) == LOGO_E_TEXT_TOO_LONG);
    CHECK(ran_more(STYLE_C, built_too("void a() { ", "; ", 8000, "}"), built("", "; ", 8000, "")) == LOGO_E_TEXT_TOO_LONG);
}

static void test_a_word_too_long(void) {
    CHECK(ran_classic(built("fd ", "x", 5000, "")) == LOGO_E_WORD_TOO_LONG && strlen(ran_error.word) == LEX_WORD_MAX);
    CHECK(ran_classic(built("make \"", "x", 5000, " 1")) == LOGO_E_WORD_TOO_LONG && ran_classic(built("print :", "x", 5000, "")) == LOGO_E_WORD_TOO_LONG);
    CHECK(ran_c(built("int ", "x", 5000, ";")) == LOGO_E_WORD_TOO_LONG && ran_c(built("print(\"", "x", 5000, "\");")) == LOGO_E_OPEN_STRING);
    CHECK(ran_classic(built("print 1", "0", 400, "")) == LOGO_E_BAD_NUMBER); /* a number of four hundred digits */
    CHECK(ran_c(built("print(1", "0", 400, ");")) == LOGO_E_BAD_NUMBER);
    CHECK(ran_classic(built("print [", "word ", 3000, "]")) == LOGO_FINE && strlen(ran_printed) < 520u); /* a long list is cut, not overrun */
}

static void test_nesting_too_deep(void) {
    CHECK(ran_classic(built("", "repeat 1 [", 30, "")) == LOGO_E_TOO_NESTED);
    CHECK(ran_classic(built("print ", "(", 30, "1")) == LOGO_E_TOO_NESTED && ran_classic(built("print ", "- ", 30, "1")) == LOGO_E_TOO_NESTED);
    CHECK(ran_classic(built("print ", "sqrt ", 30, "1")) == LOGO_E_TOO_NESTED && ran_classic(built("print ", "[", 30, "")) == LOGO_E_TOO_NESTED);
    CHECK(ran_classic(built("print ", "(", 7000, "1")) == LOGO_E_TOO_NESTED); /* thousands deep: refused, the stack not exhausted */
    CHECK(ran_c(built("", "{ ", 30, "")) == LOGO_E_TOO_NESTED && ran_c(built("print(", "(", 30, "1")) == LOGO_E_TOO_NESTED);
    CHECK(ran_c(built("print(", "!", 30, "1);")) == LOGO_E_TOO_NESTED && ran_c(built("print(", "- ", 7000, "1);")) == LOGO_E_TOO_NESTED);
    CHECK(ran_c(built("", "if (1) ", 30, ";")) == LOGO_E_TOO_NESTED || ran_c(big) == LOGO_FINE);
    CHECK(ran_c(built("", "while (1) ", 1500, ";")) == LOGO_E_TOO_NESTED && ran_c(built("", "for (;;) repeat (2) ", 800, ";")) == LOGO_E_TOO_NESTED);
    CHECK(ran_c(built("", "{ ", 8000, "")) == LOGO_E_TOO_NESTED && ran_c(built("print(sqrt(", "sqrt(", 3000, "1")) == LOGO_E_TOO_NESTED);
    CHECK(ran_classic(built("print ", "(", (uint32_t)LOGO_NEST_MAX - 1u, "1)))))))))))))))))))))))")) == LOGO_FINE); /* just inside the bound */
}

static void test_too_many_taught_words_inputs_and_names(void) {
    char *at = big;
    for (uint32_t i = 0; i < LOGO_PROCS_MAX + 1u; i++) {
        at += snprintf(at, 32, "to w%u end ", (unsigned)i);
    }
    CHECK(ran_classic(big) == LOGO_E_TOO_MANY_PROCS);
    at = big;
    for (uint32_t i = 0; i < LOGO_PROCS_MAX + 1u; i++) {
        at += snprintf(at, 32, "void w%u() { } ", (unsigned)i);
    }
    CHECK(ran_c(big) == LOGO_E_TOO_MANY_PROCS);
    CHECK(ran_classic("to w :a :b :c :d :e :f :g :h :i end") == LOGO_E_TOO_MANY_PARAMS);
    CHECK(ran_c("void w(int a, int b, int c, int d, int e, int f, int g, int h, int i) { }") == LOGO_E_TOO_MANY_PARAMS);
    CHECK(ran_c("w(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);\nvoid w(int a) { }") == LOGO_E_WRONG_COUNT);
    at = big;
    for (uint32_t i = 0; i < LOGO_NAMES_MAX + 1u; i++) {
        at += snprintf(at, 32, "make \"n%u 1 ", (unsigned)i);
    }
    CHECK(ran_classic(big) == LOGO_E_TOO_MANY_NAMES);
    at = big;
    for (uint32_t i = 0; i < LOGO_NAMES_MAX + 1u; i++) {
        at += snprintf(at, 32, "int n%u = 1; ", (unsigned)i);
    }
    CHECK(ran_c(big) == LOGO_E_TOO_MANY_NAMES);
}

static void test_too_many_numbers_kept_words_and_steps(void) {
    char *at = big;
    for (uint32_t i = 0; i < LOGO_NUMBERS_MAX + 2u; i++) {
        at += snprintf(at, 16, "fd %u ", (unsigned)i);
    }
    CHECK(ran_classic(big) == LOGO_E_TOO_BIG && ran_program.steps == 0);
    at = big;
    for (uint32_t i = 0; i < 1500u; i++) {
        at += snprintf(at, 16, "; \"w%u\n", (unsigned)i);
    }
    CHECK(ran_classic(big) == LOGO_FINE); /* in comments: nothing is kept */
    at = big;
    for (uint32_t i = 0; i < 420u; i++) {
        at += snprintf(at, 48, "print \"w%029u ", (unsigned)i);
    }
    CHECK(ran_classic(big) == LOGO_E_TOO_BIG); /* more quoted words than the pool holds */
    CHECK(ran_program.pooled <= LOGO_POOL_MAX);
    CHECK(ran_classic(built("", "fd 1 fd 1 fd 1 ", 1000, "")) == LOGO_FINE);
    CHECK(ran_classic(built("", "fd 1+1+1+1+1+1+1+1 ", 850, "")) == LOGO_E_TEXT_TOO_LONG && ran_program.steps == 0); /* more tokens than are taken */
    CHECK(ran_c(built("print(1", "&&1", 3900, ");")) == LOGO_E_TOO_BIG && ran_program.steps == 0); /* few tokens, more steps than there is room for */
    CHECK(ran_c(built("while (1) { ", "break; ", 20, "}")) == LOGO_E_TOO_BIG); /* more breaks than one loop notes */
}

/* ── numbers that are none ───────────────────────────────────────────── */

static void test_numbers_that_are_none_end_the_run_with_a_word(void) {
    static const char *const classic[] = {"print 1 / 0", "print 1 / (2 - 2)", "fd 1 / 0", "repeat 1 / 0 [fd 1]", "print sqrt -4",
                                          "print sqrt (0 - 1)", "setxy 1 / 0 5", "seth 0 / 0", "wait 1 / 0", "setpensize 1 / 0"};
    static const char *const c_like[] = {"print(1 / 0);", "print(1.0 / 0);", "print(5 % 0);", "move_turtle(1 / 0);", "repeat (1 / 0) { }",
                                         "print(sqrt(-4));", "int a = 0; a /= a;", "set_position(0 / 0, 1);", "set_pen_color(1 / 0);"};
    for (uint32_t i = 0; i < sizeof classic / sizeof classic[0]; i++) {
        enum logo_error_kind ended = ran_classic(classic[i]);
        CHECK(ended == LOGO_E_DIVIDE_BY_ZERO || ended == LOGO_E_BAD_NUMBER);
    }
    for (uint32_t i = 0; i < sizeof c_like / sizeof c_like[0]; i++) {
        enum logo_error_kind ended = ran_c(c_like[i]);
        CHECK(ended == LOGO_E_DIVIDE_BY_ZERO || ended == LOGO_E_BAD_NUMBER);
    }
    CHECK(ran_turtle.x == ran_turtle.x && ran_turtle.y == ran_turtle.y && ran_turtle.heading == ran_turtle.heading);
}

static void test_numbers_too_large_never_reach_the_turtle(void) {
    CHECK(ran_classic("make \"n 999999 repeat 50 [make \"n :n * :n]") == LOGO_E_BAD_NUMBER);
    CHECK(ran_c("float n = 999999; while (1) { n = n * n; }") == LOGO_E_BAD_NUMBER);
    CHECK(ran_c("float n = 1; while (1) { n = n / 3; }") == LOGO_E_TOO_MANY_STEPS); /* smaller and smaller is still a number */
    CHECK(ran_classic("fd 999999999999 bk 999999999999 setxy 999999999999 -999999999999 rt 999999999999") == LOGO_FINE);
    CHECK(fabs(ran_turtle.x) <= TURTLE_REACH && fabs(ran_turtle.y) <= TURTLE_REACH && ran_turtle.heading >= 0.0 && ran_turtle.heading < 360.0);
    CHECK(ran_classic("repeat 999999999999 [fd 0]") == LOGO_E_TOO_MANY_STEPS && ran_classic("repeat 0.5 [print 1] repeat -999999999 [print 1]") == LOGO_FINE);
    CHECK(ran_classic("setpensize 999999999 setpensize -5 wait -999999 wait 0") == LOGO_FINE && ran_turtle.size == 1);
    CHECK(ran_classic("print random 999999999999 print random -5 print random 0.5") == LOGO_FINE);
    CHECK(ran_classic("setpc 15.9 setpc 0") == LOGO_FINE && ran_classic("setpc 999999999999") == LOGO_E_BAD_COLOUR);
    CHECK(ran_classic("setpc [999999999999999999999999999 0 0]") == LOGO_E_BAD_COLOUR && ran_classic("setpc [nan inf 0]") == LOGO_E_BAD_COLOUR);
    CHECK(ran_c("set_pen_color(256, 0, 0);") == LOGO_E_BAD_COLOUR && ran_c("set_pen_color(-1, 0, 0);") == LOGO_E_BAD_COLOUR);
    CHECK(ran_c("int n = 999999999999; n = n + 1; print(n % 7);") == LOGO_E_BAD_NUMBER || ran_printed[0] != '\0');
}

static void test_lines_at_the_edge_of_the_world_are_drawn_safely(void) {
    struct fieldview view;
    static struct figure figure;
    struct figure_size size;
    CHECK(fieldview_begin(&view, LAYOUT_FIELD_W, LAYOUT_FIELD_H));
    CHECK(ran_classic("setpensize 20 repeat 40 [fd 999999 rt 91 fill] setxy -99999 99999 fill home") == LOGO_FINE);
    (void)fieldview_catch_up(&view, &ran_turtle, ran_turtle.segments);
    CHECK(view.drawn == ran_turtle.segments);
    figure_from(&figure, ran_turtle.segment, ran_turtle.segments);
    CHECK(figure_measure(&figure, &size) && size.spread == size.spread && size.spread < 1e6);
    fieldview_end(&view);
}

/* ── garbage ─────────────────────────────────────────────────────────── */

static uint32_t seed = 0x9e3779b9u;

static uint32_t next_random(void) {
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    return seed;
}

/* Whatever compiled is run a little: a budget of steps far below the machine's own, so that the fuzzing stays quick. */
static void run_a_little(enum logo_style style, const char *text) {
    logo_program_reset(&ran_program);
    turtle_begin(&ran_turtle, ran_segments, 2000);
    logo_machine_begin(&ran_machine, &ran_program, &ran_turtle, next_random());
    if (logo_compile_as(style, &ran_program, NULL, text, &ran_error)) {
        logo_start(&ran_machine);
        for (int slice = 0; slice < 20 && logo_run(&ran_machine, 500u, (slice & 1) != 0) != LOGO_DONE; slice++) {
            ran_machine.out_n = 0;
        }
    } else {
        char said[MESSAGE_MAX];
        message_of(&ran_error, true, said, sizeof said);
        CHECK(said[0] != '\0' && ran_program.steps == 0);
    }
    CHECK(ran_turtle.segments <= 2000u && ran_machine.values <= LOGO_VALUES_MAX && ran_machine.frames <= LOGO_FRAMES_MAX);
}

static void test_random_bytes_through_both_compilers(void) {
    char text[300];
    for (int round = 0; round < 4000; round++) {
        uint32_t n = next_random() % (sizeof text - 1u);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t r = next_random();
            text[i] = (char)((r & 0x300u) == 0 ? (r % 255u) + 1u : " \n()[]{};:\"+-*/<>=!&|,.0123456789abcdfrt#"[r % 41u]);
        }
        text[n] = '\0';
        run_a_little(STYLE_CLASSIC, text);
        run_a_little(STYLE_C, text);
    }
}

static void test_soups_of_their_own_words(void) {
    static const char *const classic[] = {"fd", "bk", "rt", "lt", "repeat", "[", "]", "(", ")", "to", "end", "w", ":n", "\"n", "make", "if", "ifelse",
                                          "stop", "output", "print", "+", "-", "*", "/", "<", ">", "=", "1", "90", "0.5", "random", "sqrt", "repcount",
                                          "setpc", "setxy", "pu", "pd", "cs", "fill", "wait", "home", "\n", ";", "999999999", "-1"};
    static const char *const c_like[] = {"move_turtle", "turn_right", "(", ")", "{", "}", ";", ",", "int", "float", "void", "w", "n", "=", "==", "!=",
                                         "<", "<=", "+=", "++", "--", "+", "-", "*", "/", "%", "&&", "||", "!", "for", "while", "repeat", "if",
                                         "else", "break", "continue", "return", "print", "random", "sqrt", "1", "90", "0.5", "RED", "main", "\n",
                                         "//", "/*", "*/", "\"s\"", "#include", "[", "&", "999999999"};
    for (int round = 0; round < 4000; round++) {
        uint32_t words = next_random() % 60u, n = 0;
        char soup[700];
        for (uint32_t i = 0; i < words; i++) {
            n += (uint32_t)snprintf(soup + n, sizeof soup - n, "%s ", classic[next_random() % (sizeof classic / sizeof classic[0])]);
        }
        soup[n] = '\0';
        run_a_little(STYLE_CLASSIC, soup);
        n = 0;
        for (uint32_t i = 0; i < words; i++) {
            n += (uint32_t)snprintf(soup + n, sizeof soup - n, "%s ", c_like[next_random() % (sizeof c_like / sizeof c_like[0])]);
        }
        soup[n] = '\0';
        run_a_little(STYLE_C, soup);
    }
}

static void test_each_style_is_handed_the_others_programs(void) {
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < lessons_count(STYLE_CLASSIC); i++) {
            const struct lesson *lesson = lessons_get(STYLE_CLASSIC, i);
            run_a_little((enum logo_style)style, lesson->in[1 - style].model);
            run_a_little((enum logo_style)style, lesson->in[1 - style].example);
        }
    }
}

static void test_truncated_programs(void) {
    const char *whole = lessons_get(STYLE_C, 19)->in[STYLE_C].example, *classic = lessons_gallery(1)->program[STYLE_CLASSIC];
    char cut[900];
    for (size_t n = 0; n < strlen(whole) && n < sizeof cut - 1u; n++) {
        memcpy(cut, whole, n);
        cut[n] = '\0';
        run_a_little(STYLE_C, cut);
    }
    for (size_t n = 0; n < strlen(classic) && n < sizeof cut - 1u; n++) {
        memcpy(cut, classic, n);
        cut[n] = '\0';
        run_a_little(STYLE_CLASSIC, cut);
    }
}

/* ── the stars' file ─────────────────────────────────────────────────── */

static void test_a_hostile_progress_file(void) {
    struct progress p;
    char path[PROGRESS_PATH], text[PROGRESS_BYTES * 3u];
    FILE *file;
    CHECK(progress_path(folder, path, sizeof path));
    memset(&p, 0, sizeof p);
    CHECK(progress_save(path, &p));
    for (int round = 0; round < 300; round++) {
        size_t n = next_random() % sizeof text;
        for (size_t i = 0; i < n; i++) {
            text[i] = (char)(next_random() % 4u == 0 ? next_random() : "0123456789 \n"[next_random() % 12u]);
        }
        memcpy(text, "rio-logo stars 1\n", n >= 17u && (round & 1) != 0 ? 17u : 0u);
        file = fopen(path, "wb");
        CHECK(file != NULL && fwrite(text, 1, n, file) == n && fclose(file) == 0);
        (void)progress_load(path, &p);
        for (uint32_t i = 0; i < LESSONS_MAX; i++) {
            CHECK(p.stars[i] <= PROGRESS_STARS); /* whatever the file says, no star count past three */
        }
        CHECK(progress_total(&p) <= LESSONS_MAX * PROGRESS_STARS);
    }
    file = fopen(path, "wb");
    CHECK(file != NULL && fputs("rio-logo stars 1\n0 3\n99999999999999999999 3\n3 99999999999999999999\n-0 3\n1 3\n", file) >= 0 && fclose(file) == 0);
    CHECK(progress_load(path, &p) && p.stars[0] == 3 && p.stars[1] == 3 && progress_total(&p) == 6);
}

static void test_a_progress_file_that_is_no_file(void) {
    struct progress p = {{3}};
    char path[PROGRESS_PATH], elsewhere[PROGRESS_PATH];
    struct stat st;
    CHECK(progress_path(folder, path, sizeof path));
    snprintf(elsewhere, sizeof elsewhere, "%s/precious", folder);
    CHECK(store_write(elsewhere, "do not touch", 12, false) == STORE_OK);
    (void)unlink(path);
    CHECK(symlink(elsewhere, path) == 0);
    CHECK(!progress_load(path, &p) && progress_total(&p) == 0); /* a link is not read through */
    p.stars[2] = 3;
    CHECK(progress_save(path, &p) && stat(elsewhere, &st) == 0 && st.st_size == 12); /* nor written through */
    CHECK(unlink(path) == 0 && mkfifo(path, 0600) == 0 && !progress_load(path, &p)); /* a pipe: not waited on */
    CHECK(unlink(path) == 0 && symlink(path, path) == 0 && !progress_load(path, &p)); /* a link to itself */
    (void)unlink(path);
}

/* ── the save folder ─────────────────────────────────────────────────── */

static void test_nothing_is_written_through_a_link_or_out_of_the_folder(void) {
    char victim[STORE_PATH], link[STORE_PATH], path[STORE_PATH], text[64];
    uint32_t n;
    snprintf(victim, sizeof victim, "%s/victim", folder), snprintf(link, sizeof link, "%s/trap.logo", folder);
    CHECK(store_write(victim, "precious", 8, false) == STORE_OK && symlink(victim, link) == 0);
    CHECK(store_write(link, "fd 1", 4, true) == STORE_IS_LINK && store_write(link, "fd 1", 4, false) == STORE_IS_LINK);
    CHECK(store_read(victim, text, sizeof text, &n) == STORE_OK && strcmp(text, "precious") == 0);
    snprintf(path, sizeof path, "%s/sub/../../escaped.logo", folder);
    CHECK(store_write(path, "x", 1, true) == STORE_BAD_NAME);
    snprintf(path, sizeof path, "%s/..", folder);
    CHECK(store_write(path, "x", 1, true) == STORE_BAD_NAME);
    snprintf(path, sizeof path, "%s/a\nb.logo", folder);
    CHECK(store_write(path, "x", 1, true) == STORE_BAD_NAME && store_write("", "x", 1, true) == STORE_BAD_NAME);
    CHECK(store_write(NULL, "x", 1, true) == STORE_BAD_NAME && store_write("etc/passwd", "x", 1, true) == STORE_BAD_NAME);
    CHECK(store_write(victim, "other", 5, false) == STORE_EXISTS && store_read(victim, text, sizeof text, &n) == STORE_OK && n == 8);
}

static void test_a_path_too_long(void) {
    static char path[STORE_PATH * 2u];
    memset(path, 'a', sizeof path - 1u);
    path[0] = '/';
    CHECK(store_write(path, "x", 1, true) == STORE_BAD_NAME && !store_path_ok(path));
    CHECK(store_style_of(path) == STYLE_CLASSIC && !store_add_suffix(path, sizeof path, ".logo"));
}

/* ── the keyboard ────────────────────────────────────────────────────── */

static uint64_t ticks;

static uint64_t clock_ms(void) {
    return ++ticks;
}

static void test_keys_without_end(void) {
    static struct app app;
    static const uint32_t keys[] = {'a', '[', '"', KEY_RETURN, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_BACKSPACE, KEY_TAB, KEY_END, KEY_HOME, KEY_PAGE_DOWN,
                                    KEY_PAGE_UP, KEY_DELETE, 0x010003b1u, 0x0101f600u, KEY_ESCAPE, KEY_F1, KEY_F5, 0xffffffffu, 0, KEY_CONTROL_L};
    CHECK(app_begin(&app, NULL, clock_ms));
    for (int round = 0; round < 60000; round++) {
        uint32_t r = next_random();
        if (r % 97u == 0) {
            (void)app_press(&app, (int32_t)(next_random() % 1400u) - 100, (int32_t)(next_random() % 800u) - 50);
        }
        (void)app_key(&app, keys[r % (sizeof keys / sizeof keys[0])], (r >> 8) % 4u != 0);
        if (r % 13u == 0) {
            app_tick(&app);
        }
    }
    CHECK(app.editor.n <= TEXTAREA_BYTES && app.editor.caret <= app.editor.n && app.editor.text[app.editor.n] == '\0');
    CHECK(app.line.n < CMDLINE_BYTES && app.line.pasts <= CMDLINE_PAST && app.log.count <= LOGBOOK_LINES);
    CHECK(app.turtle.segments <= TURTLE_SEGMENTS_MAX && app.tutor.lesson < LESSONS_MAX);
    app_end(&app);
}

static void test_the_editor_and_the_line_take_no_more_than_their_room(void) {
    static struct textarea area;
    static struct cmdline line;
    static struct logbook log_;
    for (uint32_t i = 0; i < TEXTAREA_BYTES + 5000u; i++) {
        (void)textarea_key(&area, i % 40u == 0 ? KEY_RETURN : 0x010020acu, 13);
        (void)cmdline_key(&line, 0x010020acu);
    }
    CHECK(area.n <= TEXTAREA_BYTES && area.text[area.n] == '\0' && line.n < CMDLINE_BYTES && line.text[line.n] == '\0');
    CHECK((area.text[area.n - 1u] & 0xc0) != 0xc0 && ((uint8_t)line.text[line.n - 1u] & 0xc0u) == 0x80u); /* never half a character */
    for (uint32_t i = 0; i < 100000u; i++) {
        logbook_add(&log_, LOGBOOK_PRINTED, "a line\nand another\n\nand one after an empty one");
    }
    CHECK(log_.count == LOGBOOK_LINES);
}

/* ── the check, handed nonsense ──────────────────────────────────────── */

static void test_the_check_handed_drawings_that_are_none(void) {
    static struct turtle_segment drawn[FIGURE_LINES_MAX];
    static struct figure target;
    const struct check_spec spec = {.measure = MEASURE_FIGURE, .turn = true, .flip = true, .smallest = 0.9f, .largest = 1.1f};
    const struct check_spec circle = {.measure = MEASURE_CIRCLE, .smallest = 1.0f, .largest = 1e9f};
    for (uint32_t i = 0; i < 400u; i++) {
        drawn[i] = (struct turtle_segment){NAN, INFINITY, -INFINITY, (float)i, 0, 1, MARK_LINE};
    }
    figure_from(&target, drawn, 400);
    CHECK(check_drawing(&spec, &target, drawn, 400, NULL).verdict != CHECK_RIGHT);
    CHECK(check_drawing(&circle, &target, drawn, 400, NULL).verdict != CHECK_RIGHT);
    for (uint32_t i = 0; i < 400u; i++) {
        drawn[i] = (struct turtle_segment){5, 5, 5, 5, 0, 1, MARK_LINE}; /* four hundred lines of no length */
    }
    CHECK(check_drawing(&spec, &target, drawn, 400, NULL).verdict == CHECK_EMPTY);
    for (uint32_t i = 0; i < 400u; i++) {
        drawn[i] = (struct turtle_segment){0, 0, 1e-3f * (float)i, 100, 0, 1, (uint8_t)(i % 5u)}; /* a fan of nearly the same line, marks of no kind among them */
    }
    figure_from(&target, drawn, 400);
    CHECK(check_drawing(&spec, &target, drawn, 400, NULL).verdict == CHECK_RIGHT);
    CHECK(check_drawing(&(struct check_spec){.measure = 77}, &target, drawn, 400, NULL).verdict != CHECK_VERDICTS);
}

static void test_words_handed_nonsense(void) {
    static struct wrap_line line[4];
    char said[320];
    for (int verdict = -5; verdict < CHECK_VERDICTS + 5; verdict++) {
        lessons_say_verdict(&(struct check_result){.verdict = (enum check_verdict)verdict, .have = 4000000000u, .want = 4000000000u}, NULL, STYLE_C, said,
                            sizeof said);
        CHECK(strlen(said) < sizeof said);
    }
    CHECK(wrap_text(NULL, 13.0f, "\xff\xfe\xfd \xc0\x80 \xed\xa0\x80", 3, line, 4) <= 4);
    CHECK(wrap_text(NULL, 13.0f, built("", "x", 5000, ""), 100000, line, 4) >= 1); /* a word longer than any piece is cut */
}

static void programs_that_overreach(void) {
    RUN(test_endless_loops_meet_the_budget);
    RUN(test_a_slice_never_runs_past_its_steps);
    RUN(test_endless_recursion_meets_the_depth_bound);
    RUN(test_values_kept_while_running_are_bounded);
    RUN(test_endless_printing_and_an_endless_picture);
    RUN(test_a_text_too_long);
    RUN(test_too_many_tokens);
    RUN(test_a_word_too_long);
    RUN(test_nesting_too_deep);
    RUN(test_too_many_taught_words_inputs_and_names);
    RUN(test_too_many_numbers_kept_words_and_steps);
    RUN(test_numbers_that_are_none_end_the_run_with_a_word);
    RUN(test_numbers_too_large_never_reach_the_turtle);
    RUN(test_lines_at_the_edge_of_the_world_are_drawn_safely);
}

static void garbage_files_and_keys(void) {
    RUN(test_random_bytes_through_both_compilers);
    RUN(test_soups_of_their_own_words);
    RUN(test_each_style_is_handed_the_others_programs);
    RUN(test_truncated_programs);
    RUN(test_a_hostile_progress_file);
    RUN(test_a_progress_file_that_is_no_file);
    RUN(test_nothing_is_written_through_a_link_or_out_of_the_folder);
    RUN(test_a_path_too_long);
    RUN(test_keys_without_end);
    RUN(test_the_editor_and_the_line_take_no_more_than_their_room);
    RUN(test_the_check_handed_drawings_that_are_none);
    RUN(test_words_handed_nonsense);
}

int main(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(folder, sizeof folder, "%s/cve-%ld", tmp != NULL ? tmp : "/tmp", (long)getpid());
    CHECK(mkdir(folder, 0700) == 0);
    programs_that_overreach();
    garbage_files_and_keys();
    return check_failures != 0;
}
