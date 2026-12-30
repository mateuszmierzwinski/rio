/* view: lines wrapped (or not) and stacked into a page, a language's colours, positions to points and back, only what changed laid out again, a fence reaching down the lines after it, a row as pieces. */
#include <string.h>

#include "check.h"
#include "view.h"

static uint32_t measured; /* how many characters were measured: what a layout cost */

/* Ten pixels a character; twelve in the bold face, so that a style shows in the numbers. */
static float by_face(void *ctx, struct style style, uint32_t cp, uint32_t next) {
    (void)ctx, (void)cp, (void)next;
    measured++;
    return style.face == FACE_BOLD ? 12.0f : 10.0f;
}

static struct buffer text;
static struct view page;

/* Wrapped at `width`; `markdown`: a Markdown file with its preview styling, else plain text. */
static struct view_mode mode_of(float width, bool markdown) {
    return (struct view_mode){.width = width, .wrap = true, .language = markdown ? LANG_MARKDOWN : LANG_PLAIN, .preview = markdown};
}

static void open_page_in(const char *words, struct view_mode mode) {
    CHECK(buffer_init(&text, words, (uint32_t)strlen(words)));
    CHECK(view_init(&page, &text, by_face, NULL, mode));
    CHECK(view_refresh(&page, NULL, NULL));
}

static void open_page(const char *words, float width, bool markdown) {
    open_page_in(words, mode_of(width, markdown));
}

static void close_page(void) {
    view_free(&page);
    buffer_free(&text);
}

static void test_lines_are_stacked(void) {
    int32_t row = style_row_height(NULL);
    open_page("one\n\nthe quick brown fox\nend", 100.0f, false);
    CHECK(view_height(&page) == 5 * row); /* the third line takes two rows */
    CHECK(view_line_at(&page, 0) == 0 && view_line_at(&page, row) == 1 && view_line_at(&page, 2 * row) == 2);
    CHECK(view_line_at(&page, 3 * row) == 2 && view_line_at(&page, 4 * row) == 3);
    CHECK(view_line_at(&page, -50) == 0 && view_line_at(&page, 100 * row) == 3); /* outside the page: its first and last line */
    CHECK(view_line(&page, 2)->rows == 2 && view_line(&page, 2)->top == 2 * row && view_line(&page, 1)->n == 0);
    close_page();
}

static void test_positions_and_points(void) {
    int32_t row = style_row_height(NULL);
    struct view_place place;
    open_page("one\n\nthe quick brown fox\nend", 100.0f, false);
    place = view_place(&page, 2);
    CHECK(place.line == 0 && place.row == 0 && place.x == 20.0f && place.y == 0 && place.height == row);
    place = view_place(&page, 4); /* the empty line */
    CHECK(place.line == 1 && place.x == 0.0f && place.y == row);
    place = view_place(&page, 5 + 10 + 2); /* "brown fox" is the line's second row */
    CHECK(place.line == 2 && place.row == 1 && place.x == 20.0f && place.y == 3 * row);
    CHECK(view_at(&page, 21.0f, 3 * row + 5) == 5 + 10 + 2);
    CHECK(view_at(&page, 500.0f, 0) == 3);            /* right of a line's end: its end */
    CHECK(view_at(&page, 500.0f, 2 * row) == 5 + 9);  /* right of a broken row: before the blank it was broken after */
    CHECK(view_at(&page, -10.0f, -10) == 0 && view_at(&page, 900.0f, 9000) == text.length);
    CHECK(view_row_start(&page, 5 + 12) == 5 + 10 && view_row_end(&page, 5 + 12) == 5 + 19);
    CHECK(view_row_start(&page, 5 + 3) == 5 && view_row_end(&page, 5 + 3) == 5 + 9);
    close_page();
}

static void test_only_what_changed_is_laid_out_again(void) {
    int32_t row = style_row_height(NULL), from = -1, to = -1;
    open_page("aaa\nbbb\nccc\nddd", 100.0f, false);
    measured = 0;
    CHECK(buffer_insert(&text, 5, "X", 1) && view_refresh(&page, &from, &to));
    CHECK(from == row && to == 2 * row); /* the second line's row, and no other */
    CHECK(measured <= 16);               /* one line of four characters: not the page */
    CHECK(view_height(&page) == 4 * row);
    CHECK(buffer_insert(&text, 0, "0\n1\n", 4) && view_refresh(&page, &from, &to));
    CHECK(from == 0 && to == 3 * row && view_height(&page) == 6 * row && view_line(&page, 5)->top == 5 * row);
    buffer_delete(&text, 0, text.length);
    CHECK(view_refresh(&page, &from, &to) && view_height(&page) == row && text.lines == 1);
    CHECK(view_refresh(&page, &from, &to) && from == to); /* nothing changed: nothing to draw */
    close_page();
}

static void test_a_new_width_lays_everything_out_again(void) {
    int32_t row = style_row_height(NULL);
    open_page("the quick brown fox", 1000.0f, false);
    CHECK(view_height(&page) == row);
    view_shape(&page, mode_of(50.0f, false));
    CHECK(view_refresh(&page, NULL, NULL) && view_height(&page) == 4 * row);
    close_page();
}

static void test_a_fence_reaches_the_lines_after_it(void) {
    int32_t from = 0, to = 0;
    open_page("intro\n# Head\nbody\n```\n# code\n```\n# Tail", 1000.0f, true);
    CHECK(view_line(&page, 1)->md.kind == MD_HEADING && view_line(&page, 4)->md.kind == MD_CODE);
    CHECK(view_line(&page, 6)->md.kind == MD_HEADING);
    CHECK(buffer_insert(&text, 0, "```\n", 4) && view_refresh(&page, &from, &to)); /* a fence opened above them all */
    CHECK(view_line(&page, 2)->md.kind == MD_CODE && view_line(&page, 4)->md.kind == MD_FENCE);
    CHECK(view_line(&page, 5)->md.kind == MD_HEADING && view_line(&page, 7)->md.kind == MD_CODE); /* what was code is text, and the other way */
    CHECK(to == view_height(&page)); /* every line after it may look different */
    buffer_delete(&text, 0, 4);
    CHECK(view_refresh(&page, &from, &to) && view_line(&page, 1)->md.kind == MD_HEADING && view_line(&page, 4)->md.kind == MD_CODE);
    measured = 0;
    CHECK(buffer_insert(&text, 2, "x", 1) && view_refresh(&page, &from, &to)); /* a change that opens nothing stops at its line */
    CHECK(measured <= 24 && to == style_row_height(NULL));
    close_page();
}

static void test_headings_are_taller_and_styles_measured(void) {
    struct md_line heading = {.kind = MD_HEADING, .level = 1};
    const struct view_line *line;
    open_page("# Title\nplain **bold**", 1000.0f, true);
    CHECK(view_height(&page) == style_row_height(&heading) + style_row_height(NULL));
    line = view_line(&page, 0);
    CHECK(line->row_height == style_row_height(&heading) && line->baseline == style_baseline(&heading));
    CHECK(view_place(&page, 7).x == 7 * 12.0f);  /* a heading is bold all through */
    CHECK(view_place(&page, 8 + 14).x == 8 * 10.0f + 4 * 12.0f + 2 * 10.0f); /* "plain **" regular, "bold" bold, "**" regular */
    view_shape(&page, mode_of(1000.0f, false));
    CHECK(view_refresh(&page, NULL, NULL) && view_height(&page) == 2 * style_row_height(NULL)); /* shown plain: one size */
    CHECK(view_place(&page, 7).x == 70.0f);
    close_page();
}

static void test_a_list_items_rows_hang_under_its_text(void) {
    const struct view_line *line;
    open_page("- one two three four", 100.0f, true);
    line = view_line(&page, 0);
    CHECK(line->md.kind == MD_LIST && line->rows == 3 && line->wrap.indent == 20.0f);
    CHECK(view_place(&page, line->row[1].start).x == 20.0f);
    view_shape(&page, mode_of(100.0f, false));
    CHECK(view_refresh(&page, NULL, NULL) && view_line(&page, 0)->wrap.indent == 0.0f); /* plain text does not hang */
    close_page();
}

static void test_a_row_as_pieces(void) {
    struct view_piece piece[12];
    const struct view_line *line;
    uint32_t count;
    open_page("a *b* `c`\td", 1000.0f, true);
    line = view_line(&page, 0);
    count = view_pieces(&page, line, 0, piece, 12);
    CHECK(count == 10);
    CHECK(piece[0].start == 0 && piece[0].end == 2 && piece[0].x == 0.0f && piece[0].width == 20.0f && piece[0].style.ink == INK_TEXT);
    CHECK(piece[1].end == 3 && piece[1].style.ink == INK_DIM && piece[2].style.ink == INK_EMPH && piece[2].x == 30.0f);
    CHECK(piece[6].style.face == FACE_MONO && piece[6].style.tinted && piece[6].end == 8);
    CHECK(piece[8].tab && piece[8].x == 90.0f && piece[8].width == 30.0f && !piece[9].tab); /* to the next stop, at 120 */
    CHECK(view_pieces(&page, line, 0, piece, 3) == 3); /* no more than there is room for */
    close_page();
}

static void test_long_runs_are_cut_into_pieces_between_characters(void) {
    static char words[1024];
    struct view_piece piece[8];
    uint32_t count;
    memcpy(words, "abc", 3); /* the characters after it begin at odd bytes: a cut at 200 would split one */
    for (int i = 3; i < 499; i += 2) {
        memcpy(words + i, "\xc5\xbc", 2);
    }
    words[499] = '\0';
    open_page(words, 100000.0f, false);
    count = view_pieces(&page, view_line(&page, 0), 0, piece, 8);
    CHECK(count == 3 && piece[0].end <= VIEW_PIECE_BYTES && piece[2].end == 499);
    CHECK(piece[0].end == 199 && piece[1].start == 199 && piece[1].end == 399); /* 'a','b','c' and 98 two-byte characters: 199 bytes */
    close_page();
}

static void test_lines_not_wrapped_are_one_row_each(void) {
    int32_t row = style_row_height(NULL);
    struct view_mode mode = {.width = 100.0f, .wrap = false, .language = LANG_PLAIN};
    open_page_in("one\nthe quick brown fox jumps\nend", mode);
    CHECK(view_height(&page) == 3 * row && view_line(&page, 1)->rows == 1);
    CHECK(view_place(&page, 4 + 25).x == 250.0f && view_place(&page, 4 + 25).y == row); /* far right of the page's width, in its one row */
    CHECK(view_at(&page, 251.0f, row) == 4 + 25 && view_at(&page, 9000.0f, row) == 4 + 25); /* a point out there finds its character */
    CHECK(view_at(&page, 104.0f, row + 3) == 4 + 10);
    CHECK(view_row_start(&page, 4 + 12) == 4 && view_row_end(&page, 4 + 12) == 4 + 25); /* Home and End: the whole line */
    CHECK(view_widest(&page, 0, 3 * row) == 250.0f && view_widest(&page, 0, row) == 30.0f); /* of the lines that show */
    CHECK(view_widest(&page, 2 * row, 3 * row) == 30.0f);
    view_shape(&page, mode_of(100.0f, false));
    CHECK(view_refresh(&page, NULL, NULL) && view_height(&page) == 5 * row); /* wrapped again: three rows for the long line */
    close_page();
}

static void test_only_the_pieces_that_show_are_given(void) {
    struct view_piece piece[8];
    struct view_mode mode = {.width = 100.0f, .wrap = false, .language = LANG_PLAIN};
    static char words[1001];
    uint32_t count;
    memset(words, 'x', 1000);
    open_page_in(words, mode);
    count = view_pieces_within(&page, view_line(&page, 0), 0, 4100.0f, 4200.0f, piece, 8);
    CHECK(count == 1 && piece[0].start == 400 && piece[0].end == 600 && piece[0].x == 4000.0f); /* the piece of 200 that holds x 4100 */
    CHECK(view_pieces_within(&page, view_line(&page, 0), 0, 20000.0f, 20100.0f, piece, 8) == 0); /* past the line's end */
    CHECK(view_pieces_within(&page, view_line(&page, 0), 0, 1990.0f, 2010.0f, piece, 8) == 2);
    CHECK(view_pieces(&page, view_line(&page, 0), 0, piece, 8) == 5);
    close_page();
}

static void test_a_language_colours_and_keeps_one_size(void) {
    struct view_piece piece[8];
    struct view_mode mode = {.width = 1000.0f, .wrap = true, .language = LANG_C};
    const struct view_line *line;
    int32_t from = 0, to = 0;
    open_page_in("int x; /* open\nstill */ return 1;\n# Heading", mode);
    line = view_line(&page, 0);
    CHECK(view_pieces(&page, line, 0, piece, 8) == 3 && piece[0].style.ink == INK_TYPE && piece[2].style.ink == INK_COMMENT);
    CHECK(piece[0].style.face == FACE_MONO && piece[2].style.face == FACE_MONO && piece[2].style.size == 0);
    line = view_line(&page, 1);
    CHECK(view_pieces(&page, line, 0, piece, 8) == 6 && piece[0].style.ink == INK_COMMENT && piece[2].style.ink == INK_KEYWORD);
    CHECK(view_height(&page) == 3 * style_row_height(NULL)); /* every row one height */
    buffer_delete(&text, 7, 2); /* the comment's opening taken out: the line after is code again */
    CHECK(view_refresh(&page, &from, &to) && to == 2 * style_row_height(NULL)); /* and the scan went on just that far */
    CHECK(view_pieces(&page, view_line(&page, 1), 0, piece, 8) >= 3 && piece[0].style.ink == INK_TEXT);
    mode.language = LANG_MARKDOWN; /* Markdown in colours: a heading is an ink, not a size */
    view_shape(&page, mode);
    CHECK(view_refresh(&page, NULL, NULL) && view_height(&page) == 3 * style_row_height(NULL));
    CHECK(view_pieces(&page, view_line(&page, 2), 0, piece, 8) == 2 && piece[1].style.ink == INK_HEADING && piece[1].style.face == FACE_MONO);
    mode.preview = true; /* and with the preview styling it is the larger bold line it was */
    view_shape(&page, mode);
    CHECK(view_refresh(&page, NULL, NULL) && view_line(&page, 2)->row_height > style_row_height(NULL));
    mode.language = LANG_C; /* which is Markdown's alone: a C file stays as it was */
    view_shape(&page, mode);
    CHECK(view_refresh(&page, NULL, NULL) && view_height(&page) == 3 * style_row_height(NULL));
    close_page();
}

int main(void) {
    test_lines_not_wrapped_are_one_row_each();
    test_only_the_pieces_that_show_are_given();
    test_a_language_colours_and_keeps_one_size();
    test_lines_are_stacked();
    test_positions_and_points();
    test_only_what_changed_is_laid_out_again();
    test_a_new_width_lays_everything_out_again();
    test_a_fence_reaches_the_lines_after_it();
    test_headings_are_taller_and_styles_measured();
    test_a_list_items_rows_hang_under_its_text();
    test_a_row_as_pieces();
    test_long_runs_are_cut_into_pieces_between_characters();
    return CHECKS_DONE();
}
