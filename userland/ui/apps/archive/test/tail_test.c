#include <string.h>

#include "check.h"
#include "tail.h"

static void feed(struct tail *t, const char *text) {
    tail_feed(t, text, strlen(text));
}

static void test_progress_is_counted_and_not_kept(void) {
    struct tail t;
    char text[512];
    tail_init(&t, 'x');
    feed(&t, "x a.txt\nx dir/\nx di");
    feed(&t, "r/b\nbsdtar: Error exit delayed from previous errors.\n");
    tail_end(&t);
    CHECK(t.counted == 3 && t.kept == 1);
    CHECK(tail_text(&t, text, sizeof text) == 1 && strcmp(text, "bsdtar: Error exit delayed from previous errors.") == 0);
}

static void test_only_the_last_lines_are_kept(void) {
    struct tail t;
    char text[1024];
    tail_init(&t, 0);
    feed(&t, "one\ntwo\nthree\nfour\nfive\nsix");
    tail_end(&t);
    CHECK(t.kept == 6 && t.counted == 0);
    CHECK(tail_text(&t, text, sizeof text) == TAIL_LINES && strcmp(text, "three\nfour\nfive\nsix") == 0);
    CHECK(strcmp(tail_line(&t, 0), "three") == 0 && strcmp(tail_line(&t, 3), "six") == 0 && tail_line(&t, 4)[0] == '\0');
}

static void test_nothing_said(void) {
    struct tail t;
    char text[8] = "junk";
    tail_init(&t, 'x');
    tail_end(&t);
    CHECK(tail_text(&t, text, sizeof text) == 0 && text[0] == '\0' && tail_line(&t, 0)[0] == '\0');
    feed(&t, "\n\n\n");
    CHECK(t.kept == 0);
}

static void test_hostile_bytes_become_text(void) {
    struct tail t;
    static char longest[TAIL_LINE * 3u];
    tail_init(&t, 'x');
    tail_feed(&t, "a\033[2Jb\0c\rd\177\n", 12);
    CHECK(strcmp(tail_line(&t, 0), "a?[2Jb?c?d?") == 0);
    memset(longest, 'L', sizeof longest - 1u);
    feed(&t, longest);
    feed(&t, "\nafter\n");
    CHECK(strlen(tail_line(&t, 1)) == TAIL_LINE - 1u && strcmp(tail_line(&t, 2), "after") == 0);
}

static void test_too_little_room(void) {
    struct tail t;
    char text[6];
    tail_init(&t, 0);
    feed(&t, "abcdefgh\nij\n");
    (void)tail_text(&t, text, sizeof text);
    CHECK(strcmp(text, "abcde") == 0);
    CHECK(tail_text(&t, text, 0) == 2);
}

int main(void) {
    RUN(test_progress_is_counted_and_not_kept);
    RUN(test_only_the_last_lines_are_kept);
    RUN(test_nothing_said);
    RUN(test_hostile_bytes_become_text);
    RUN(test_too_little_room);
    return check_failures != 0;
}
