/* markdown, style: the kinds of line, the spans, what a fence carries from line to line; hostile lines scanned in one pass, and timed. */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "markdown.h"
#include "style.h"

#define ROOM 64u

static struct md_span span[ROOM];

static struct md_line scan(const char *text, uint16_t state) {
    return md_scan(text, (uint32_t)strlen(text), state, span, ROOM);
}

/* Whether some span is exactly the bytes `words` of `text`, in `style`. */
static bool styled(const char *text, const struct md_line *line, const char *words, uint8_t style) {
    const char *at = strstr(text, words);
    for (uint32_t i = 0; at != NULL && i < line->spans; i++) {
        if (span[i].start == (uint32_t)(at - text) && span[i].end - span[i].start == strlen(words) && span[i].style == style) {
            return true;
        }
    }
    return false;
}

/* Whether the spans are in order, inside the line, and none empty or overlapping. */
static bool spans_are_sound(const struct md_line *line, uint32_t n) {
    uint32_t end = 0;
    for (uint32_t i = 0; i < line->spans; i++) {
        if (span[i].start < end || span[i].end <= span[i].start || span[i].end > n || span[i].style == 0) {
            return false;
        }
        end = span[i].end;
    }
    return true;
}

static void test_headings(void) {
    const char *text = "## Two *levels*";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(line.kind == MD_HEADING && line.level == 2 && line.text_at == 3 && line.state == MD_OUTSIDE);
    CHECK(styled(text, &line, "##", MD_MARK) && styled(text, &line, "levels", MD_EMPH));
    CHECK(scan("###### six", MD_OUTSIDE).level == 6);
    CHECK(scan("#", MD_OUTSIDE).kind == MD_HEADING);
    CHECK(scan("####### seven", MD_OUTSIDE).kind == MD_PARAGRAPH); /* seven is no heading */
    CHECK(scan("#hashtag", MD_OUTSIDE).kind == MD_PARAGRAPH);      /* no blank after it */
    CHECK(scan("text # not at the start", MD_OUTSIDE).kind == MD_PARAGRAPH);
}

static void test_emphasis_and_strong(void) {
    const char *text = "a *one* and _two_ and **three** and __four__ and ***five***";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(line.kind == MD_PARAGRAPH && spans_are_sound(&line, (uint32_t)strlen(text)));
    CHECK(styled(text, &line, "one", MD_EMPH) && styled(text, &line, "two", MD_EMPH));
    CHECK(styled(text, &line, "three", MD_STRONG) && styled(text, &line, "four", MD_STRONG));
    CHECK(styled(text, &line, "five", MD_EMPH | MD_STRONG));
    CHECK(styled(text, &line, "**", MD_MARK) && styled(text, &line, "***", MD_MARK));
    text = "**strong with *emphasis* inside**";
    line = scan(text, MD_OUTSIDE);
    CHECK(styled(text, &line, "strong with ", MD_STRONG) && styled(text, &line, "emphasis", MD_STRONG | MD_EMPH));
    CHECK(styled(text, &line, " inside", MD_STRONG));
}

static void test_marks_that_are_not_emphasis(void) {
    CHECK(scan("snake_case_name and 2 * 3 * 4", MD_OUTSIDE).spans == 0); /* '_' inside words, '*' between blanks */
    CHECK(scan("*never closed", MD_OUTSIDE).spans == 0);
    CHECK(scan("closed only* here", MD_OUTSIDE).spans == 0);
    CHECK(scan("**two but then one*", MD_OUTSIDE).spans == 0);
    CHECK(scan("****", MD_OUTSIDE).spans == 0 || scan("****", MD_OUTSIDE).kind == MD_RULE);
    CHECK(scan("a ****four**** b", MD_OUTSIDE).spans == 0); /* a run past three is only itself */
    const char *text = "\\*not emphasis\\*";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(line.spans == 2 && span[0].style == MD_MARK && span[0].end == 1); /* only the backslashes, dimmed */
}

static void test_code_spans(void) {
    const char *text = "use `printf(\"*x*\")` and ``a ` b`` here";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(styled(text, &line, "printf(\"*x*\")", MD_CODE_SPAN)); /* nothing inside is looked at */
    CHECK(styled(text, &line, "a ` b", MD_CODE_SPAN) && styled(text, &line, "``", MD_MARK));
    CHECK(scan("an `unclosed span", MD_OUTSIDE).spans == 0);
    text = "*emphasis ends `in code*` here";
    line = scan(text, MD_OUTSIDE);
    CHECK(spans_are_sound(&line, (uint32_t)strlen(text)) && styled(text, &line, "in code*", MD_EMPH | MD_CODE_SPAN));
    CHECK(!styled(text, &line, " here", MD_EMPH)); /* the code span took the closing mark: emphasis ends with it */
}

static void test_links(void) {
    const char *text = "see [the *plan*](https://example.org/a_b) now";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(spans_are_sound(&line, (uint32_t)strlen(text)));
    CHECK(styled(text, &line, "the ", MD_LINK) && styled(text, &line, "plan", MD_LINK | MD_EMPH));
    CHECK(styled(text, &line, "https://example.org/a_b", MD_URL) && styled(text, &line, "](", MD_MARK));
    CHECK(scan("[not a link] (apart)", MD_OUTSIDE).spans == 0);
    CHECK(scan("[text](never closed", MD_OUTSIDE).spans == 0);
    CHECK(scan("[[[[nested](", MD_OUTSIDE).spans == 0);
    text = "[[inner](u)]";
    line = scan(text, MD_OUTSIDE);
    CHECK(styled(text, &line, "inner", MD_LINK) && styled(text, &line, "u", MD_URL)); /* the innermost brackets are the link */
}

static void test_lists(void) {
    const char *text = "  - an item with `code`";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(line.kind == MD_LIST && line.text_at == 4 && styled(text, &line, "-", MD_BULLET) && styled(text, &line, "code", MD_CODE_SPAN));
    CHECK(scan("* star", MD_OUTSIDE).kind == MD_LIST && scan("+ plus", MD_OUTSIDE).kind == MD_LIST);
    line = scan("12. twelfth", MD_OUTSIDE);
    CHECK(line.kind == MD_LIST && line.text_at == 4 && span[0].style == MD_BULLET && span[0].end == 3);
    CHECK(scan("3) third", MD_OUTSIDE).kind == MD_LIST && scan("-", MD_OUTSIDE).kind == MD_LIST);
    CHECK(scan("-not an item", MD_OUTSIDE).kind == MD_PARAGRAPH);
    CHECK(scan("1.5 is a number", MD_OUTSIDE).kind == MD_PARAGRAPH);
    CHECK(scan("1234567890. too many digits", MD_OUTSIDE).kind == MD_PARAGRAPH);
}

static void test_quotes_and_rules(void) {
    const char *text = "> > quoted **twice**";
    struct md_line line = scan(text, MD_OUTSIDE);
    CHECK(line.kind == MD_PARAGRAPH && line.quote == 2 && line.text_at == 4 && styled(text, &line, "twice", MD_STRONG));
    line = scan("> - an item in a quote", MD_OUTSIDE);
    CHECK(line.kind == MD_LIST && line.quote == 1 && line.text_at == 4);
    CHECK(scan("> ```", MD_OUTSIDE).state == MD_OUTSIDE); /* no fence opens behind a quote's mark */
    CHECK(scan("---", MD_OUTSIDE).kind == MD_RULE && scan("* * *", MD_OUTSIDE).kind == MD_RULE && scan("_____", MD_OUTSIDE).kind == MD_RULE);
    CHECK(scan("--", MD_OUTSIDE).kind == MD_PARAGRAPH && scan("--- x", MD_OUTSIDE).kind != MD_RULE);
    CHECK(scan("", MD_OUTSIDE).kind == MD_PARAGRAPH && scan("", MD_OUTSIDE).spans == 0);
}

static void test_a_fence_is_carried_from_line_to_line(void) {
    struct md_line open = scan("```c", MD_OUTSIDE), inside, shorter, close;
    CHECK(open.kind == MD_FENCE && open.state != MD_OUTSIDE);
    inside = scan("# not a heading, *not* emphasis", open.state);
    CHECK(inside.kind == MD_CODE && inside.spans == 0 && inside.state == open.state);
    CHECK(scan("~~~", open.state).kind == MD_CODE); /* the other fence's character does not close it */
    close = scan("  ```  ", open.state);
    CHECK(close.kind == MD_FENCE && close.state == MD_OUTSIDE);
    open = scan("~~~~ text", MD_OUTSIDE);
    shorter = scan("~~~", open.state);
    CHECK(open.kind == MD_FENCE && shorter.kind == MD_CODE); /* a shorter run does not close a longer fence */
    CHECK(scan("~~~~~", open.state).state == MD_OUTSIDE);
    CHECK(scan("``` not `a` fence", MD_OUTSIDE).kind == MD_PARAGRAPH); /* a backtick after the run: a code span, no fence */
    CHECK(scan("``", MD_OUTSIDE).state == MD_OUTSIDE);
}

static void test_spans_past_the_room_are_left_out(void) {
    char text[1024];
    struct md_line line;
    text[0] = '\0';
    for (int i = 0; i < 100; i++) {
        strcat(text, "*a* ");
    }
    line = scan(text, MD_OUTSIDE);
    CHECK(line.spans == ROOM && spans_are_sound(&line, (uint32_t)strlen(text)));
    CHECK(md_scan(text, (uint32_t)strlen(text), MD_OUTSIDE, NULL, 0).spans == 0); /* no room at all: nothing written */
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

#define HOSTILE_BYTES (1u << 20)
#define HOSTILE_SPANS 4096u
#define HOSTILE_SECONDS 1.0 /* a megabyte takes tens of milliseconds when the scan is one pass; a scan that looks ahead from every mark takes minutes */

/* A megabyte made of `unit` over and over, scanned inside the time a single pass takes, with sound spans. */
static void scan_a_megabyte_of(const char *unit, uint16_t state) {
    static struct md_span many[HOSTILE_SPANS];
    char *text = malloc(HOSTILE_BYTES);
    size_t unit_bytes = strlen(unit);
    struct md_line line;
    double began;
    uint32_t end = 0;
    CHECK(text != NULL);
    for (size_t i = 0; i < HOSTILE_BYTES; i++) {
        text[i] = unit[i % unit_bytes];
    }
    began = seconds_now();
    line = md_scan(text, HOSTILE_BYTES, state, many, HOSTILE_SPANS);
    if (seconds_now() - began > HOSTILE_SECONDS) {
        fprintf(stderr, "a megabyte of \"%s\" took %.2f s\n", unit, seconds_now() - began);
        failures++;
    }
    for (uint32_t i = 0; i < line.spans; i++) {
        CHECK(many[i].start >= end && many[i].end > many[i].start && many[i].end <= HOSTILE_BYTES);
        end = many[i].end;
    }
    free(text);
}

static void test_hostile_lines_take_one_pass(void) {
    static const char *const units[] = {
        "*", "**", "*a ", "_a ", "**a ", "***a ", "a* ", "*a* ", "[", "[a", "[a](", "[a]", "](", "[[a](b", "`", "`a ", "` `` ``` ```` ````` ", "``` ",
        "\\", "\\*", "> ", ">", "#", "- ", "*_`[", "_*a*_ [x](y) `z` ", "*a _b `c [d ", "a]) ", "~", "1. ", "\t", "\xc5\xbc*",
    };
    for (size_t i = 0; i < sizeof units / sizeof units[0]; i++) {
        scan_a_megabyte_of(units[i], MD_OUTSIDE);
    }
    scan_a_megabyte_of("```", 3u);  /* inside a fence that this line may or may not close */
    scan_a_megabyte_of("*a* ", 3u); /* a fence never closed: every line is code, and costs nothing more */
}

static void test_styles(void) {
    struct md_line paragraph = {.kind = MD_PARAGRAPH}, heading = {.kind = MD_HEADING, .level = 1}, code = {.kind = MD_CODE};
    struct md_line fence = {.kind = MD_FENCE}, odd = {.kind = MD_HEADING, .level = 9};
    CHECK(style_plain().face == FACE_MONO && style_plain().ink == INK_TEXT);
    CHECK(style_of(&paragraph, 0).face == FACE_REGULAR && style_of(&paragraph, 0).ink == INK_TEXT);
    CHECK(style_of(&paragraph, MD_STRONG).face == FACE_BOLD && style_of(&paragraph, MD_EMPH).ink == INK_EMPH);
    CHECK(style_of(&paragraph, MD_CODE_SPAN).face == FACE_MONO && style_of(&paragraph, MD_CODE_SPAN).tinted);
    CHECK(style_of(&paragraph, MD_LINK | MD_EMPH).ink == INK_LINK && style_of(&paragraph, MD_URL).ink == INK_DIM);
    CHECK(style_of(&paragraph, MD_MARK).ink == INK_DIM && style_of(&paragraph, MD_BULLET).ink == INK_BULLET);
    CHECK(style_of(&heading, 0).face == FACE_BOLD && style_of(&heading, 0).size == 1);
    CHECK(style_of(&code, 0).face == FACE_MONO && style_of(&code, 0).ink == INK_CODE && style_of(&fence, 0).ink == INK_DIM);
    CHECK(style_px(style_of(&heading, 0)) > style_px(style_of(&paragraph, 0)));
    CHECK(style_row_height(&heading) > style_row_height(&paragraph) && style_row_height(NULL) == style_row_height(&paragraph));
    CHECK(style_baseline(&heading) < style_row_height(&heading) && style_baseline(NULL) < style_row_height(NULL));
    CHECK(style_of(&odd, 0).size == 0 && style_row_height(&odd) == style_row_height(&paragraph)); /* a level that is none: body size */
}

int main(void) {
    test_headings();
    test_emphasis_and_strong();
    test_marks_that_are_not_emphasis();
    test_code_spans();
    test_links();
    test_lists();
    test_quotes_and_rules();
    test_a_fence_is_carried_from_line_to_line();
    test_spans_past_the_room_are_left_out();
    test_hostile_lines_take_one_pass();
    test_styles();
    return CHECKS_DONE();
}
