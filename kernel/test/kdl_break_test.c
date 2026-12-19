/* The break-in sequence (core/kdl_break.h). */
#include "core/kdl_break.h"

#include <string.h>

#include "ktest.h"

static uint32_t hits(struct kdl_break *b, const char *bytes, size_t n) {
    uint32_t found = 0;
    for (size_t i = 0; i < n; i++) {
        found += kdl_break_byte(b, (uint8_t)bytes[i]) ? 1u : 0u;
    }
    return found;
}

static void the_default_sequence_once_each(void) {
    struct kdl_break b;
    kdl_break_default(&b);
    KTEST_CHECK(hits(&b, "\x1d\x1dkdl", 5) == 1);
    KTEST_CHECK(hits(&b, "ls -l\r\n\x1d\x1dkdl\x1d\x1dkdl", 17) == 2);
    KTEST_CHECK(hits(&b, "\x1d\x1d\x1dkdl", 6) == 1); /* it overlaps its own start */
}

static void nothing_else_is_it(void) {
    struct kdl_break b;
    kdl_break_default(&b);
    KTEST_CHECK(hits(&b, "kdl\x1dkdl\x1d\x1dkd\x1d\x1dKDL\x1d\x1d kdl", 25) == 0);
    KTEST_CHECK(hits(&b, "\0\0\0\0\0\0", 6) == 0);
}

static void another_sequence_or_none(void) {
    struct kdl_break b;
    KTEST_CHECK(kdl_break_configure(&b, "0102fF", 6) && hits(&b, "\x01\x02\xff", 3) == 1);
    KTEST_CHECK(kdl_break_configure(&b, "0000", 4) && hits(&b, "\x01", 1) == 0 && hits(&b, "\0\0", 2) == 1);
    KTEST_CHECK(kdl_break_configure(&b, "off", 3) && hits(&b, "\x1d\x1dkdl", 5) == 0);
}

static void a_bad_option_keeps_the_default(void) {
    static const char *const bad[] = {"", "1d", "1d1", "1dxx", "on", "000102030405060708"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        struct kdl_break b;
        KTEST_CHECK(!kdl_break_configure(&b, bad[i], strlen(bad[i])));
        KTEST_CHECK(hits(&b, "\x1d\x1dkdl", 5) == 1);
    }
}

int main(void) {
    KTEST_RUN(the_default_sequence_once_each);
    KTEST_RUN(nothing_else_is_it);
    KTEST_RUN(another_sequence_or_none);
    KTEST_RUN(a_bad_option_keeps_the_default);
    return ktest_failures();
}
