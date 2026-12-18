/* The machine's name: the default, a change, and the refusals. */
#include "core/utsname.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static void test_the_name_starts_as_quokka_and_changes(void) {
    KTEST_CHECK(strcmp(utsname_host(), "quokka") == 0);
    KTEST_CHECK(utsname_set_host("binnacle", 8) == KERR_OK && strcmp(utsname_host(), "binnacle") == 0);
    KTEST_CHECK(utsname_set_host("ab", 1) == KERR_OK && strcmp(utsname_host(), "a") == 0);
    KTEST_CHECK(utsname_set_host("", 0) == KERR_OK && utsname_host()[0] == '\0');
}

static void test_bad_names_are_refused_and_change_nothing(void) {
    char long_name[UTS_NAME_MAX + 2u];
    memset(long_name, 'x', sizeof long_name);
    KTEST_CHECK(utsname_set_host("keep", 4) == KERR_OK);
    KTEST_CHECK(utsname_set_host(long_name, UTS_NAME_MAX + 1u) == KERR_INVAL);
    KTEST_CHECK(utsname_set_host("a\0b", 3) == KERR_INVAL);
    KTEST_CHECK(utsname_set_host(NULL, 3) == KERR_INVAL);
    KTEST_CHECK(strcmp(utsname_host(), "keep") == 0);
    KTEST_CHECK(utsname_set_host(long_name, UTS_NAME_MAX) == KERR_OK && strlen(utsname_host()) == UTS_NAME_MAX);
}

int main(void) {
    KTEST_RUN(test_the_name_starts_as_quokka_and_changes);
    KTEST_RUN(test_bad_names_are_refused_and_change_nothing);
    return ktest_failures();
}
