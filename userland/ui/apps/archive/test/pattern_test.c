#include <string.h>

#include "check.h"
#include "pattern.h"

static void test_plain_names(void) {
    char out[PATTERN_MAX];
    CHECK(pattern_exactly("abs", out, sizeof out) && strcmp(out, "^abs$") == 0);
    CHECK(pattern_exactly("dir one/a.txt", out, sizeof out) && strcmp(out, "^dir one/a.txt$") == 0);
    CHECK(pattern_with_inside("abs", out, sizeof out) && strcmp(out, "./abs") == 0);
    CHECK(pattern_with_inside("-dash", out, sizeof out) && strcmp(out, "./-dash") == 0);
    CHECK(pattern_with_inside("new\nline", out, sizeof out) && strcmp(out, "./new\nline") == 0);
}

/* Each of these was tried against libarchive 3.8.7's matcher on the host: the escaped form matches the name and only it. */
static void test_every_special_byte_is_escaped(void) {
    char out[PATTERN_MAX];
    CHECK(pattern_exactly("star*[q]?.txt", out, sizeof out) && strcmp(out, "^star\\*\\[q\\]\\?.txt$") == 0);
    CHECK(pattern_exactly("back\\slash", out, sizeof out) && strcmp(out, "^back\\\\slash$") == 0);
    CHECK(pattern_exactly("^hat", out, sizeof out) && strcmp(out, "^\\^hat$") == 0);
    CHECK(pattern_exactly("end$", out, sizeof out) && strcmp(out, "^end\\$$") == 0);
    CHECK(pattern_with_inside("^hat", out, sizeof out) && strcmp(out, "./\\^hat") == 0);
    CHECK(pattern_with_inside("end$", out, sizeof out) && strcmp(out, "./end\\$") == 0);
    CHECK(pattern_with_inside("{a,b}!", out, sizeof out) && strcmp(out, "./{a,b}!") == 0);
}

static void test_what_cannot_be_a_pattern(void) {
    char out[PATTERN_MAX], small[8];
    char longest[ENTRY_NAME_MAX];
    CHECK(!pattern_exactly("", out, sizeof out) && !pattern_exactly(NULL, out, sizeof out));
    CHECK(!pattern_with_inside("", out, sizeof out));
    CHECK(!pattern_exactly("abcdef", small, sizeof small));
    CHECK(pattern_exactly("abcde", small, sizeof small) && strcmp(small, "^abcde$") == 0);
    CHECK(!pattern_exactly("ab***", small, sizeof small));
    CHECK(!pattern_exactly("a", small, 2));
    memset(longest, '*', sizeof longest - 1u);
    longest[sizeof longest - 1u] = '\0';
    CHECK(pattern_exactly(longest, out, sizeof out) && strlen(out) == 2u * (ENTRY_NAME_MAX - 1u) + 2u);
}

int main(void) {
    RUN(test_plain_names);
    RUN(test_every_special_byte_is_escaped);
    RUN(test_what_cannot_be_a_pattern);
    return check_failures != 0;
}
