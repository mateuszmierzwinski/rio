/* lines, bracket, gutter, status, findbar: lines moved in and out, the blanks a line begins with, a line number typed; the bracket that answers one; the line numbers' column; the status line's words; the find bar's parts. */
#include <stdlib.h>
#include <string.h>

#include "bracket.h"
#include "check.h"
#include "findbar.h"
#include "gutter.h"
#include "lines.h"
#include "status.h"

/* Whether `made` (the test's to free) is exactly the `n` bytes wanted. */
static bool gives(char *made, uint32_t n, const char *wanted) {
    bool same = made != NULL && n == strlen(wanted) && memcmp(made, wanted, n) == 0;
    free(made);
    return same;
}

static bool moves_in_to(const char *text, bool spaces, const char *wanted) {
    uint32_t n = 0;
    char *made = lines_indented(text, (uint32_t)strlen(text), spaces, &n);
    return gives(made, n, wanted);
}

/* Whether the lines moved out are those wanted, the first of them having lost `lost` bytes. */
static bool moves_out_to(const char *text, const char *wanted, uint32_t lost) {
    uint32_t n = 0, first_lost = 99;
    char *made = lines_unindented(text, (uint32_t)strlen(text), &n, &first_lost);
    return gives(made, n, wanted) && first_lost == lost;
}

static void test_leading_blanks_and_tab(void) {
    char put[LINES_INDENT_WIDTH];
    CHECK(lines_leading_blanks("  \t x ", 6) == 4 && lines_leading_blanks("x  ", 3) == 0 && lines_leading_blanks("   ", 3) == 3);
    CHECK(lines_leading_blanks("", 0) == 0 && lines_leading_blanks("    x", 2) == 2); /* no further than the bytes given */
    CHECK(lines_tab(false, 0, put) == 1 && put[0] == '\t' && lines_tab(false, 3, put) == 1);
    CHECK(lines_tab(true, 0, put) == 4 && memcmp(put, "    ", 4) == 0 && lines_tab(true, 1, put) == 3 && lines_tab(true, 7, put) == 1);
    CHECK(lines_tab(true, 8, put) == 4);
}

static void test_lines_move_in(void) {
    CHECK(moves_in_to("a\nb", false, "\ta\n\tb"));
    CHECK(moves_in_to("a\n\n  b\n", true, "    a\n\n      b\n")); /* an empty line stays empty */
    CHECK(moves_in_to("", true, "") && moves_in_to("\n\n", false, "\n\n"));
    CHECK(moves_in_to("x", true, "    x"));
}

static void test_lines_move_out(void) {
    CHECK(moves_out_to("\ta\n\t\tb", "a\n\tb", 1));               /* one step, not all of them */
    CHECK(moves_out_to("    a\n  b\n      c", "a\nb\n  c", 4));     /* up to four spaces */
    CHECK(moves_out_to("a\n b", "a\nb", 0));                        /* a line with none loses nothing */
    CHECK(moves_out_to("", "", 0) && moves_out_to("x", "x", 0));
    CHECK(moves_out_to("  \n\n ", "\n\n", 2));
    CHECK(moves_out_to(" \tx", "\tx", 1));                          /* a space before a tab: the space */
}

static void test_a_line_number_typed(void) {
    CHECK(lines_number("12", 2, 100) == 12 && lines_number(" 7 ", 3, 100) == 7 && lines_number("1", 1, 1) == 1);
    CHECK(lines_number("0", 1, 100) == 1 && lines_number("999", 3, 100) == 100); /* brought into the text */
    CHECK(lines_number("99999999999999999999999", 23, 100) == 100);              /* however long */
    CHECK(lines_number("", 0, 100) == 0 && lines_number("  ", 2, 100) == 0 && lines_number("12a", 3, 100) == 0);
    CHECK(lines_number("-3", 2, 100) == 0 && lines_number("1 2", 3, 100) == 0 && lines_number("x", 1, 100) == 0);
}

static void test_brackets(void) {
    struct buffer b;
    const char *text = "f(a[1], {b}) ] (";
    uint32_t one = 99, other = 99;
    CHECK(buffer_init(&b, text, (uint32_t)strlen(text)));
    CHECK(bracket_match(&b, 1, &one, &other) && one == 1 && other == 11); /* the caret before '(' */
    CHECK(bracket_match(&b, 12, &one, &other) && one == 11 && other == 1); /* after ')' */
    CHECK(bracket_match(&b, 3, &one, &other) && one == 3 && other == 5);   /* between "a" and "[": the one after it */
    CHECK(bracket_match(&b, 10, &one, &other) && one == 10 && other == 8);
    CHECK(bracket_match(&b, 11, &one, &other) && one == 11); /* between '}' and ')': the one after wins */
    CHECK(!bracket_match(&b, 0, &one, &other) && !bracket_match(&b, 7, &one, &other)); /* no bracket there */
    CHECK(!bracket_match(&b, 13, &one, &other) && !bracket_match(&b, 14, &one, &other)); /* a ']' that nothing opened */
    CHECK(!bracket_match(&b, 15, &one, &other) && !bracket_match(&b, 16, &one, &other) && !bracket_match(&b, 900, &one, &other)); /* a '(' never closed */
    buffer_free(&b);
}

static void test_a_bracket_out_of_reach_is_not_looked_for(void) {
    struct buffer b;
    uint32_t n = BRACKET_REACH + 100u, one = 0, other = 0;
    char *text = malloc(n);
    CHECK(text != NULL);
    memset(text, ' ', n);
    text[0] = '(', text[BRACKET_REACH - 1u] = ')', text[50] = '[', text[n - 1u] = ']';
    CHECK(buffer_init(&b, text, n));
    CHECK(bracket_match(&b, 0, &one, &other) && other == BRACKET_REACH - 1u); /* the furthest that is looked at */
    CHECK(!bracket_match(&b, 50, &one, &other) && !bracket_match(&b, n, &one, &other)); /* further than that, either way */
    buffer_free(&b);
    free(text);
}

static void test_the_gutter(void) {
    char number[GUTTER_NUMBER];
    CHECK(gutter_digits(0) == 2 && gutter_digits(1) == 2 && gutter_digits(99) == 2 && gutter_digits(100) == 3 && gutter_digits(99999) == 5);
    CHECK(gutter_digits(UINT32_MAX) == 10);
    CHECK(gutter_width(5, 8.0f) == 2 * GUTTER_PAD + 16 && gutter_width(1000, 8.4f) == 2 * GUTTER_PAD + 34); /* rounded up to whole pixels */
    CHECK(gutter_width(99, 8.0f) == gutter_width(1, 8.0f) && gutter_width(100, 8.0f) > gutter_width(99, 8.0f));
    CHECK(gutter_number(0, number) == 1 && strcmp(number, "1") == 0 && gutter_number(41, number) == 2 && strcmp(number, "42") == 0);
    CHECK(gutter_number(UINT32_MAX - 1u, number) == 10 && strlen(number) < GUTTER_NUMBER);
}

static void test_the_status_line(void) {
    struct status_facts facts = {.line = 12, .column = 5, .selected = 34, .language = "Markdown", .wrap = true, .endings = "LF"};
    char out[96], tight[8];
    status_format(&facts, out, sizeof out);
    CHECK(strcmp(out, "12:5     Sel 34     Markdown     Wrap on     LF") == 0);
    facts = (struct status_facts){.line = 1, .column = 1, .language = "Plain text", .endings = "CRLF"};
    status_format(&facts, out, sizeof out);
    CHECK(strcmp(out, "1:1     Sel 0     Plain text     Wrap off     CRLF") == 0);
    status_format(&facts, tight, sizeof tight);
    CHECK(strlen(tight) == sizeof tight - 1u); /* cut to the room, and ended */
}

static bool lies_in(struct canvas_rect inner, struct canvas_rect outer) {
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w && inner.y + inner.h <= outer.y + outer.h;
}

static void test_the_find_bar(void) {
    struct canvas_rect bar = {0, 400, 760, 2 * FINDBAR_ROW}, part;
    CHECK(findbar_height(false, false) == 0 && findbar_height(false, true) == 0);
    CHECK(findbar_height(true, false) == FINDBAR_ROW && findbar_height(true, true) == 2 * FINDBAR_ROW);
    for (int p = FINDBAR_FIND; p < FINDBAR_PARTS; p++) {
        part = findbar_rect(bar, (enum findbar_part)p);
        CHECK(part.w > 0 && part.h > 0 && lies_in(part, bar));
        CHECK(p == FINDBAR_COUNT || findbar_at(bar, true, part.x + part.w / 2, part.y + part.h / 2) == (enum findbar_part)p);
        CHECK(findbar_label((enum findbar_part)p) != NULL);
    }
    part = findbar_rect(bar, FINDBAR_REPLACE);
    CHECK(findbar_at(bar, false, part.x + 2, part.y + 2) == FINDBAR_NOTHING); /* the second row is not there when only finding */
    part = findbar_rect(bar, FINDBAR_COUNT);
    CHECK(findbar_at(bar, true, part.x + 2, part.y + 2) == FINDBAR_NOTHING); /* the count is only shown */
    CHECK(findbar_at(bar, true, 2, 402) == FINDBAR_NOTHING && findbar_at(bar, true, -5, 9000) == FINDBAR_NOTHING);
    CHECK(findbar_rect(bar, FINDBAR_NOTHING).w == 0 && findbar_rect(bar, FINDBAR_PARTS).w == 0 && findbar_label(FINDBAR_PARTS)[0] == '\0');
    CHECK(findbar_rect(bar, FINDBAR_FIND).x == findbar_rect(bar, FINDBAR_REPLACEMENT).x); /* the boxes one under the other */
    bar.w = 360; /* the narrowest window: the boxes keep some width */
    CHECK(findbar_rect(bar, FINDBAR_FIND).w >= 40);
}

int main(void) {
    test_leading_blanks_and_tab();
    test_lines_move_in();
    test_lines_move_out();
    test_a_line_number_typed();
    test_brackets();
    test_a_bracket_out_of_reach_is_not_looked_for();
    test_the_gutter();
    test_the_status_line();
    test_the_find_bar();
    return CHECKS_DONE();
}
