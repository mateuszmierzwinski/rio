#include <string.h>

#include "check.h"
#include "tools.h"

static void test_the_builtin_when_nothing_overrides(void) {
    CHECK(strcmp(tools_path(NULL, TOOLS_BSDTAR), "/usr/bin/bsdtar") == 0);
    CHECK(strcmp(tools_path("", TOOLS_BSDCAT), "/usr/bin/bsdcat") == 0);
}

static void test_an_override_from_the_root(void) {
    CHECK(strcmp(tools_path("/tmp/fake", TOOLS_BSDTAR), "/tmp/fake") == 0);
}

static void test_a_relative_override_is_refused(void) {
    CHECK(strcmp(tools_path("bsdtar", TOOLS_BSDTAR), TOOLS_BSDTAR) == 0);
    CHECK(strcmp(tools_path("./bsdtar", TOOLS_BSDTAR), TOOLS_BSDTAR) == 0);
    CHECK(strcmp(tools_path("/", TOOLS_BSDTAR), TOOLS_BSDTAR) == 0);
}

int main(void) {
    RUN(test_the_builtin_when_nothing_overrides);
    RUN(test_an_override_from_the_root);
    RUN(test_a_relative_override_is_refused);
    return check_failures != 0;
}
