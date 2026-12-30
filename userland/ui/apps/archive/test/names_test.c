#include <string.h>

#include "check.h"
#include "names.h"

static void read_all(struct names *n, const char *text, size_t piece) {
    size_t length = strlen(text);
    names_init(n);
    for (size_t at = 0; at < length; at += piece) {
        names_feed(n, text + at, length - at < piece ? length - at : piece);
    }
    names_end(n);
}

static void test_good_names_pass(void) {
    struct names n;
    char verdict[200];
    read_all(&n, "a.txt\ndir/\ndir/b c\nnew\\nline\nback\\\\slash\n-dash\n./x\nlast", 5);
    CHECK(n.seen == 8 && !n.refused);
    names_verdict(&n, verdict, sizeof verdict);
    CHECK(verdict[0] == '\0');
}

static void test_the_first_bad_name_is_remembered(void) {
    struct names n;
    char verdict[200];
    read_all(&n, "ok\nsub/../../etc/cron.d/x\n/second/bad\n", 64);
    CHECK(n.refused && !n.unreadable && n.why == NAME_CLIMBS && n.seen == 3);
    CHECK(strcmp(n.shown, "sub/../../etc/cron.d/x") == 0);
    names_verdict(&n, verdict, sizeof verdict);
    CHECK(strstr(verdict, "Nothing was extracted") != NULL && strstr(verdict, "sub/../../etc/cron.d/x") != NULL);
    read_all(&n, "/etc/passwd\n", 64);
    CHECK(n.refused && n.why == NAME_ABSOLUTE);
    read_all(&n, "a\n\nb\n", 64);
    CHECK(n.refused && n.why == NAME_EMPTY);
}

static void test_escaped_names_are_checked_as_they_are(void) {
    struct names n;
    read_all(&n, "a\\057..\\057b\n", 64); /* "a/../b" with its slashes written in octal */
    CHECK(n.refused && n.why == NAME_CLIMBS);
    read_all(&n, "\\056\\056/x\n", 64);
    CHECK(n.refused && n.why == NAME_CLIMBS);
    read_all(&n, "bad\\001name/..\n", 64);
    CHECK(n.refused && strcmp(n.shown, "bad?name/..") == 0);
}

static void test_a_name_too_long_to_check_refuses(void) {
    static char text[NAMES_LINE_MAX + 64];
    struct names n;
    char verdict[200];
    memset(text, 'a', NAMES_LINE_MAX + 10u);
    text[NAMES_LINE_MAX + 10u] = '\n';
    read_all(&n, text, 500);
    CHECK(n.refused && n.unreadable && n.seen == 1);
    names_verdict(&n, verdict, sizeof verdict);
    CHECK(strstr(verdict, "too long") != NULL);
    memset(text, 'a', NAMES_LINE_MAX);
    text[NAMES_LINE_MAX] = '\n', text[NAMES_LINE_MAX + 1u] = '\0';
    read_all(&n, text, 500);
    CHECK(!n.refused);
}

static void test_unescape(void) {
    char out[16];
    CHECK(names_unescape("a\\tb", 4, out, sizeof out) && strcmp(out, "a\tb") == 0);
    CHECK(names_unescape("\\\\", 2, out, sizeof out) && strcmp(out, "\\") == 0);
    CHECK(names_unescape("\\303\\263", 8, out, sizeof out) && strcmp(out, "\xc3\xb3") == 0);
    CHECK(names_unescape("a\\qb", 4, out, sizeof out) && strcmp(out, "a\\qb") == 0);
    CHECK(names_unescape("end\\", 4, out, sizeof out) && strcmp(out, "end\\") == 0);
    CHECK(!names_unescape("a\\000b", 6, out, sizeof out));
    CHECK(!names_unescape("a\0b", 3, out, sizeof out));
    CHECK(!names_unescape("abcd", 4, out, 4));
    CHECK(!names_unescape("", 0, out, 0));
    CHECK(names_unescape("\\777", 4, out, sizeof out) == false);
}

int main(void) {
    RUN(test_good_names_pass);
    RUN(test_the_first_bad_name_is_remembered);
    RUN(test_escaped_names_are_checked_as_they_are);
    RUN(test_a_name_too_long_to_check_refuses);
    RUN(test_unescape);
    return check_failures != 0;
}
