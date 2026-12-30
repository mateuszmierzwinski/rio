#include <stdio.h>
#include <string.h>

#include "check.h"
#include "mtree.h"

/* What libarchive 3.8.7 wrote for a tar made on the host (2026-12-30), names and all. */
static const char REAL[] = "#mtree\n"
                           "./-dash time=1798642324.0 type=file size=2\n"
                           "./abs time=1798642324.0 type=link link=/etc/passwd\n"
                           "./back\\134slash time=1798642324.0 type=file size=2\n"
                           "./new\\012line time=1798642324.0 type=file size=1\n"
                           "./ok time=1798642324.0 type=link link=dir\\040one\n"
                           "./rel time=1798642324.0 type=link link=../../up\n"
                           "./star*[q]?.txt time=1798642324.0 type=file size=2\n"
                           "./za\\305\\274\\303\\263\\305\\202\\304\\207.txt time=1798642324.0 type=file size=3\n"
                           "./dir\\040one time=1798642324.0 type=dir\n"
                           "./dir\\040one/sub time=1798642324.0 type=dir\n"
                           "./dir\\040one/sub/a\\040b.txt time=1798642324.0 type=file size=6\n";

static void read_all(const char *text, size_t n, size_t piece, struct mtree *m, struct entries *list) {
    mtree_init(m);
    entries_init(list);
    for (size_t at = 0; at < n; at += piece) {
        mtree_feed(m, text + at, n - at < piece ? n - at : piece, list);
    }
    mtree_end(m, list);
}

static void test_a_real_listing(void) {
    struct mtree m;
    struct entries list;
    read_all(REAL, sizeof REAL - 1u, 4096, &m, &list);
    CHECK(m.state == MTREE_READING && m.refused == 0 && list.n == 11);
    CHECK(strcmp(entries_name(&list, 0), "-dash") == 0 && list.e[0].size == 2 && list.e[0].time == 1798642324);
    CHECK(list.e[1].type == ENTRY_LINK && strcmp(entries_link(&list, 1), "/etc/passwd") == 0);
    CHECK(strcmp(entries_name(&list, 2), "back\\slash") == 0);
    CHECK(strcmp(entries_name(&list, 3), "new\nline") == 0);
    CHECK(strcmp(entries_link(&list, 4), "dir one") == 0);
    CHECK(strcmp(entries_name(&list, 6), "star*[q]?.txt") == 0);
    CHECK(strcmp(entries_name(&list, 7), "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87.txt") == 0);
    CHECK(list.e[8].type == ENTRY_DIR && strcmp(entries_name(&list, 10), "dir one/sub/a b.txt") == 0);
    CHECK(list.unpacked == 16);
    entries_free(&list);
}

static void test_any_size_of_piece_gives_the_same(void) {
    struct mtree m;
    struct entries list;
    for (size_t piece = 1; piece < 40; piece += 3) {
        read_all(REAL, sizeof REAL - 1u, piece, &m, &list);
        CHECK(list.n == 11 && m.refused == 0 && strcmp(entries_name(&list, 10), "dir one/sub/a b.txt") == 0);
        entries_free(&list);
    }
}

static void test_what_is_no_listing_gives_nothing(void) {
    static const char text[] = "./a type=file size=1\n#mtree\n./b type=file\n";
    struct mtree m;
    struct entries list;
    read_all(text, sizeof text - 1u, 64, &m, &list);
    CHECK(m.state == MTREE_NOT_MTREE && list.n == 0);
    entries_free(&list);
    read_all("", 0, 64, &m, &list);
    CHECK(m.state == MTREE_NEW && list.n == 0);
    entries_free(&list);
    read_all("#mtreeX\n./a type=file\n", 22, 64, &m, &list);
    CHECK(m.state == MTREE_NOT_MTREE && list.n == 0);
    entries_free(&list);
}

static void test_lines_that_say_nothing_or_are_refused(void) {
    static const char text[] = "\n#mtree v2\n# a comment\n\n/set type=file\n"
                               "./good type=file size=3 mode=0644 uid=0 sha256digest=abc\n"
                               "./bad\\9 type=file\n"       /* no octal escape */
                               "./nul\\000 type=file\n"     /* an escaped 0 byte */
                               "./big size=99999999999999999999999 type=file\n"
                               "./neg size=-1 type=file\n"
                               "./when time=soon type=file\n"
                               ". type=dir\n"
                               "./ type=dir\n"
                               "./folded type=file \\\n    size=9\n"
                               "./last type=dir"; /* no newline after it */
    struct mtree m;
    struct entries list;
    read_all(text, sizeof text - 1u, 7, &m, &list);
    CHECK(m.state == MTREE_READING && list.n == 3 && m.refused == 7);
    CHECK(strcmp(entries_name(&list, 0), "good") == 0 && list.e[0].size == 3);
    CHECK(strcmp(entries_name(&list, 1), "folded") == 0 && list.e[1].size == 9);
    CHECK(strcmp(entries_name(&list, 2), "last") == 0 && list.e[2].type == ENTRY_DIR);
    entries_free(&list);
}

static void test_an_overlong_line_is_dropped_whole(void) {
    static char text[MTREE_LINE_MAX * 3u];
    struct mtree m;
    struct entries list;
    size_t n = (size_t)snprintf(text, sizeof text, "#mtree\n./");
    memset(text + n, 'a', MTREE_LINE_MAX + 100u);
    n += MTREE_LINE_MAX + 100u;
    n += (size_t)snprintf(text + n, sizeof text - n, " type=file size=1\n./after type=file size=2\n");
    read_all(text, n, 1000, &m, &list);
    CHECK(list.n == 1 && m.refused == 1 && strcmp(entries_name(&list, 0), "after") == 0);
    entries_free(&list);
}

static void test_unescape(void) {
    char out[16];
    CHECK(mtree_unescape("a\\040b", 6, out, sizeof out) && strcmp(out, "a b") == 0);
    CHECK(mtree_unescape("", 0, out, sizeof out) && out[0] == '\0');
    CHECK(mtree_unescape("\\377", 4, out, sizeof out) && (unsigned char)out[0] == 0xffu);
    CHECK(!mtree_unescape("\\400", 4, out, sizeof out));
    CHECK(!mtree_unescape("\\04", 3, out, sizeof out));
    CHECK(!mtree_unescape("\\", 1, out, sizeof out));
    CHECK(!mtree_unescape("\\08x", 4, out, sizeof out));
    CHECK(!mtree_unescape("a\0b", 3, out, sizeof out));
    CHECK(!mtree_unescape("abcd", 4, out, 4));
    CHECK(mtree_unescape("abc", 3, out, 4));
    CHECK(!mtree_unescape("a", 1, out, 0));
}

static void test_one_line(void) {
    char name[ENTRY_NAME_MAX], link[ENTRY_NAME_MAX];
    struct entry_fields fields;
    static const char line[] = "./a/b//  time=-5.25\ttype=link link=x\\040y size=18446744073709551615";
    CHECK(mtree_line(line, sizeof line - 1u, &fields, name, link));
    CHECK(strcmp(fields.name, "a/b") == 0 && fields.time == -5 && fields.type == ENTRY_LINK && strcmp(fields.link, "x y") == 0);
    CHECK(fields.size == UINT64_MAX);
    CHECK(mtree_line("./x type=socket", 15, &fields, name, link) && fields.type == ENTRY_OTHER);
    CHECK(mtree_line("./x", 3, &fields, name, link) && fields.type == ENTRY_FILE && fields.link == NULL);
    CHECK(!mtree_line("./x size=18446744073709551616", 29, &fields, name, link));
    CHECK(!mtree_line("./x time=1.2.3", 14, &fields, name, link));
    CHECK(!mtree_line("./x size=", 9, &fields, name, link));
    CHECK(!mtree_line("# ./x", 5, &fields, name, link));
    CHECK(!mtree_line("   ", 3, &fields, name, link));
    CHECK(!mtree_line("./a\0b type=file", 15, &fields, name, link));
}

static void test_names_at_the_bound(void) {
    static char line[ENTRY_NAME_MAX + 64];
    char name[ENTRY_NAME_MAX], link[ENTRY_NAME_MAX];
    struct entry_fields fields;
    memset(line, 'n', ENTRY_NAME_MAX - 1u);
    snprintf(line + ENTRY_NAME_MAX - 1u, 64, " type=file");
    CHECK(mtree_line(line, strlen(line), &fields, name, link) && strlen(fields.name) == ENTRY_NAME_MAX - 1u);
    memset(line, 'n', ENTRY_NAME_MAX);
    snprintf(line + ENTRY_NAME_MAX, 64, " type=file");
    CHECK(!mtree_line(line, strlen(line), &fields, name, link));
}

int main(void) {
    RUN(test_a_real_listing);
    RUN(test_any_size_of_piece_gives_the_same);
    RUN(test_what_is_no_listing_gives_nothing);
    RUN(test_lines_that_say_nothing_or_are_refused);
    RUN(test_an_overlong_line_is_dropped_whole);
    RUN(test_unescape);
    RUN(test_one_line);
    RUN(test_names_at_the_bound);
    return check_failures != 0;
}
