/* syntax, against hostile text: random bytes and pathological nests through
 * every scanner, from random states and from the states the scanners leave.
 * Nothing is asked of what is coloured: only that every scan ends, that its
 * spans are in order and inside the line, and that nothing past the line's
 * end was looked at (the line stands at the very end of its memory, for a
 * build with -fsanitize=address; and the same line before two different
 * tails must scan the same). */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "syntax.h"

#define ROOM 256u
#define LONGEST 3000u
#define TAIL 64u
#define ROUNDS 3000u

static uint64_t seed = 0x9e3779b97f4a7c15u;

/* xorshift: the same bytes every run. */
static uint32_t chance(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)(seed >> 16);
}

/* The bytes scanners make something of, which a random line is mostly made of. */
static const char marks[] = "\"'`\\/*#<>!-&;:{}()[]@$=.%_ \t0123456789abcxyzEeif\n\r";

static void fill_at_random(char *text, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        text[i] = chance() % 8u != 0 ? marks[chance() % (sizeof marks - 1u)] : (char)(chance() & 0xffu);
    }
}

/* Whether the spans are in order, inside the line, none empty or overlapping, each of a class. */
static bool is_sound(const struct span *span, const struct syn_line *line, uint32_t n) {
    uint32_t end = 0;
    for (uint32_t i = 0; i < line->spans; i++) {
        if (span[i].start < end || span[i].end <= span[i].start || span[i].end > n || span[i].style == SYN_TEXT || span[i].style >= SYN_CLASSES) {
            return false;
        }
        end = span[i].end;
    }
    return line->spans <= ROOM && line->ground < SYN_CLASSES;
}

/* The line scanned where it ends its memory, and again before each of two
 * tails that would change the scan if it read them: sound, and the same
 * each time. The state it leaves. */
static uint32_t scan_and_check(enum syn_language language, const char *text, uint32_t n, uint32_t state) {
    static struct span at_the_end[ROOM], before_a_tail[ROOM];
    char *exact = malloc(n != 0 ? n : 1u), *tailed = malloc((size_t)n + TAIL);
    struct syn_line first = {0}, again;
    CHECK(exact != NULL && tailed != NULL);
    if (exact != NULL && tailed != NULL) {
        memcpy(exact, text, n);
        memcpy(tailed, text, n);
        first = syn_scan(language, exact, n, state, at_the_end, ROOM);
        CHECK(is_sound(at_the_end, &first, n));
        for (int tail = 0; tail < 2; tail++) {
            memset(tailed + n, tail == 0 ? '"' : '*', TAIL);
            memcpy(tailed + n, tail == 0 ? "*/-->'`\"\"\"</style></script>}" : "\\\\//<!--<a b='/*`{", 18);
            again = syn_scan(language, tailed, n, state, before_a_tail, ROOM);
            CHECK(again.spans == first.spans && again.state == first.state && again.ground == first.ground);
            CHECK(memcmp(at_the_end, before_a_tail, first.spans * sizeof at_the_end[0]) == 0);
        }
    }
    free(exact);
    free(tailed);
    return first.state;
}

static void test_random_bytes_from_random_states(void) {
    static char text[LONGEST];
    for (uint32_t round = 0; round < ROUNDS; round++) {
        uint32_t n = chance() % 5u == 0 ? chance() % LONGEST : chance() % 80u;
        fill_at_random(text, n);
        for (int language = 0; language < LANGUAGES; language++) {
            uint32_t state = round % 3u == 0 ? chance() : round % 3u == 1 ? chance() & 0xffffu : SYN_START;
            (void)scan_and_check((enum syn_language)language, text, n, state);
        }
    }
}

/* A text of random lines read from top to bottom, each line after what the one before left: the states a real file reaches. */
static void test_random_lines_one_after_another(void) {
    static char text[200];
    for (int language = 0; language < LANGUAGES; language++) {
        uint32_t state = SYN_START;
        for (uint32_t line = 0; line < ROUNDS; line++) {
            uint32_t n = chance() % sizeof text;
            fill_at_random(text, n);
            state = scan_and_check((enum syn_language)language, text, n, state);
        }
    }
}

/* `unit` written `times` over, with `end` after it. */
static uint32_t nest(char *text, const char *unit, uint32_t times, const char *end) {
    size_t unit_bytes = strlen(unit), end_bytes = strlen(end);
    for (uint32_t i = 0; i < times; i++) {
        memcpy(text + i * unit_bytes, unit, unit_bytes);
    }
    memcpy(text + times * unit_bytes, end, end_bytes);
    return (uint32_t)(times * unit_bytes + end_bytes);
}

static void test_pathological_nests(void) {
    static const struct {
        const char *unit, *end;
    } nests[] = {
        {"\"", ""},        {"'", "x"},        {"`", ""},          {"\"\"\"", "\""},  {"'''", "''"},      {"\\", ""},        {"\\\"", "\\"},
        {"/*", ""},        {"/*", "*"},       {"*/", "/"},        {"/*/", ""},       {"<", ""},          {"<<<<<<", "<a"},  {"<a ", "b="},
        {"<a b='", ""},    {"<!--", "--"},    {"<!---", ">"},     {"<![", ""},       {"<style>", "</st"}, {"<script>", "</scrip"},
        {"<script>/*", ""}, {"<style>{", ""}, {"(", ")"},         {"((", ""},        {"[", ""},          {"[[", "]"},       {"{", ""},
        {"{{", "}"},       {"{[(", ")]}"},    {"${", ""},         {"$", ""},         {"&", ";"},         {"&#", ""},        {"@", "{"},
        {"#", ""},         {"# ", ""},        {"- ", ":"},        {"a=", "\""},      {"1e+", ""},        {"0x", "."},       {"```", "`"},
        {"*_", "*"},       {"[a](", ""},      {"\xff", ""},       {"\xc5", "\xbc"},  {"a\\", ""},        {"#include <", ""}, {"#define \\", "\\"},
    };
    static char text[16u * 4000u + 16u]; /* the longest unit is ten bytes */
    for (size_t i = 0; i < sizeof nests / sizeof nests[0]; i++) {
        uint32_t n = nest(text, nests[i].unit, 4000, nests[i].end);
        for (int language = 0; language < LANGUAGES; language++) {
            uint32_t left = scan_and_check((enum syn_language)language, text, n, SYN_START);
            left = scan_and_check((enum syn_language)language, text, n, left);
            (void)scan_and_check((enum syn_language)language, text, n / 2u + 1u, left); /* and cut in the middle of a unit */
        }
    }
}

static void test_the_shortest_lines(void) {
    static const char *const shortest[] = {"", "\"", "'", "`", "\\", "/", "*", "<", ">", "&", "#", "$", "{", "}", "@", "-", ".", "0", "a", "\xc5", "!", "="};
    for (size_t i = 0; i < sizeof shortest / sizeof shortest[0]; i++) {
        for (int language = 0; language < LANGUAGES; language++) {
            for (uint32_t state = 0; state < 0x800u; state += 1u + state / 16u) {
                (void)scan_and_check((enum syn_language)language, shortest[i], (uint32_t)strlen(shortest[i]), state);
                (void)scan_and_check((enum syn_language)language, shortest[i], (uint32_t)strlen(shortest[i]), state << 8);
            }
        }
    }
}

int main(void) {
    test_the_shortest_lines();
    test_pathological_nests();
    test_random_bytes_from_random_states();
    test_random_lines_one_after_another();
    return CHECKS_DONE();
}
