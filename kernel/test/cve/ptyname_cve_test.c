/* `/dev/pts/<n>` from an attacker's `open`: one name per slave, nothing past
 * the table, and no read past the string's end. */
#include "core/ptyname.h"

#include "ktest.h"

#define LIMIT 16u

static void test_canonical_names(void) {
    KTEST_CHECK(ptyname_number("/dev/pts/0", LIMIT) == 0u);
    KTEST_CHECK(ptyname_number("/dev/pts/7", LIMIT) == 7u);
    KTEST_CHECK(ptyname_number("/dev/pts/15", LIMIT) == 15u);
}

static void test_hostile_names_are_refused(void) {
    static const char *const bad[] = {
        "/dev/pts/16", "/dev/pts/", "/dev/pts", "/dev/pts/00", "/dev/pts/07", "/dev/pts/-1",
        "/dev/pts/+1", "/dev/pts/1a", "/dev/pts/1/", "/dev/pts/ 1", "/dev/pts/4294967297",
        "/dev/pts/99999999999999999999", "/dev/pts/../ptmx", "/dev/ptmx", "dev/pts/1",
        "/DEV/pts/1", "", "/dev/pts/1\x7f",
    };
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(ptyname_number(bad[i], LIMIT) == LIMIT);
    }
    KTEST_CHECK(ptyname_number(NULL, LIMIT) == LIMIT);
}

/* A value that wraps 32 bits back into range must still be refused. */
static void test_no_wrap_into_range(void) {
    KTEST_CHECK(ptyname_number("/dev/pts/4294967296", LIMIT) == LIMIT); /* 2^32 */
    KTEST_CHECK(ptyname_number("/dev/pts/4294967299", 0xffffffffu) == 0xffffffffu);
}

int main(void) {
    KTEST_RUN(test_canonical_names);
    KTEST_RUN(test_hostile_names_are_refused);
    KTEST_RUN(test_no_wrap_into_range);
    return ktest_failures();
}
