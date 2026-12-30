#include <string.h>

#include "check.h"
#include "safe.h"

static void test_names_that_are_fine(void) {
    static const char *const fine[] = {"a", "a/b/c.txt", "./a", "a/./b", "..a", "a..", "a/..b/c", "...", "-dash", "a b", "C", "1:x"};
    for (size_t i = 0; i < sizeof fine / sizeof fine[0]; i++) {
        CHECK(safe_name(fine[i]) == NAME_FINE);
    }
}

static void test_names_that_are_refused(void) {
    CHECK(safe_name("") == NAME_EMPTY && safe_name(NULL) == NAME_EMPTY);
    CHECK(safe_name("/etc/passwd") == NAME_ABSOLUTE && safe_name("/") == NAME_ABSOLUTE);
    CHECK(safe_name("..") == NAME_CLIMBS && safe_name("../x") == NAME_CLIMBS && safe_name("a/../../x") == NAME_CLIMBS);
    CHECK(safe_name("a/..") == NAME_CLIMBS && safe_name("./../x") == NAME_CLIMBS);
    CHECK(safe_name("a\\..\\b") == NAME_CLIMBS && safe_name("..\\x") == NAME_CLIMBS);
    CHECK(safe_name("C:\\Windows") == NAME_WINDOWS && safe_name("c:x") == NAME_WINDOWS && safe_name("\\\\host\\share") == NAME_WINDOWS);
}

static void test_the_words(void) {
    CHECK(safe_name_words(NAME_FINE)[0] == '\0');
    CHECK(strstr(safe_name_words(NAME_CLIMBS), "..") != NULL);
    CHECK(safe_name_words(NAME_ABSOLUTE)[0] != '\0' && safe_name_words(NAME_WINDOWS)[0] != '\0');
    CHECK(safe_name_words((enum safe_name)77)[0] != '\0');
}

static void test_links_that_stay_inside(void) {
    CHECK(safe_link("ok", "dir one"));
    CHECK(safe_link("a/b/link", "../c"));
    CHECK(safe_link("a/b/link", "../../top"));
    CHECK(safe_link("a/link", "./x/../y"));
    CHECK(safe_link("link", "a/../b"));
    CHECK(safe_link("./a/link", "../x"));
}

static void test_links_that_point_outside(void) {
    CHECK(!safe_link("abs", "/etc/passwd"));
    CHECK(!safe_link("rel", "../../up"));
    CHECK(!safe_link("rel", ".."));
    CHECK(!safe_link("a/b/link", "../../../x"));
    CHECK(!safe_link("a/link", "x/../../../y"));
    CHECK(!safe_link("link", ""));
    CHECK(!safe_link("link", NULL) && !safe_link(NULL, "x"));
    CHECK(!safe_link("link", "C:\\x") && !safe_link("link", "\\x"));
    CHECK(!safe_link("a/link", "..\\..\\x"));
    CHECK(!safe_link("./link", "../x"));
}

static void test_bombs(void) {
    const uint64_t gib = 1ull << 30;
    CHECK(safe_bomb(100, 50, 1000) == BOMB_NONE);
    CHECK(safe_bomb(1001, 50, 1000) == BOMB_NO_ROOM);
    CHECK(safe_bomb(2 * gib, 1000, 100 * gib) == BOMB_RATIO);
    CHECK(safe_bomb(gib, 1, 100 * gib) == BOMB_NONE);       /* not over 1 GiB */
    CHECK(safe_bomb(gib + 1u, 1, 100 * gib) == BOMB_RATIO);
    CHECK(safe_bomb(2200000000u, 2200000u, 100 * gib) == BOMB_NONE); /* exactly 1000 times is not more */
    CHECK(safe_bomb(2200000001u, 2200000u, 100 * gib) == BOMB_RATIO);
    CHECK(safe_bomb(2 * gib, 0, 100 * gib) == BOMB_RATIO);
    CHECK(safe_bomb(UINT64_MAX, UINT64_MAX, UINT64_MAX) == BOMB_NONE);
    CHECK(safe_bomb(UINT64_MAX, 5, UINT64_MAX) == BOMB_RATIO);
    CHECK(safe_bomb(UINT64_MAX, 5, 0) == BOMB_NO_ROOM);
    CHECK(safe_bomb(0, 0, 0) == BOMB_NONE);
}

int main(void) {
    RUN(test_names_that_are_fine);
    RUN(test_names_that_are_refused);
    RUN(test_the_words);
    RUN(test_links_that_stay_inside);
    RUN(test_links_that_point_outside);
    RUN(test_bombs);
    return check_failures != 0;
}
