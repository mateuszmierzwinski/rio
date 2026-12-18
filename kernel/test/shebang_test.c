/* The `#!` line: what a script names, and Linux's rules for the rest. */
#include "core/shebang.h"

#include <stdint.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static int parse(const char *text, struct shebang *s) {
    return shebang_parse((const uint8_t *)text, (uint32_t)strlen(text), s);
}

static void test_interpreter_alone(void) {
    struct shebang s;
    KTEST_CHECK(parse("#!/sbin/openrc-run\n\ncommand=/sbin/sshd\n", &s) == KERR_OK);
    KTEST_CHECK(strcmp(s.interp, "/sbin/openrc-run") == 0 && !s.has_arg);
}

static void test_blanks_and_one_argument(void) {
    struct shebang s;
    KTEST_CHECK(parse("#! \t/bin/sh  -e -x \t\nrest", &s) == KERR_OK);
    KTEST_CHECK(strcmp(s.interp, "/bin/sh") == 0);
    KTEST_CHECK(s.has_arg && strcmp(s.arg, "-e -x") == 0); /* one word, as Linux */
}

static void test_a_file_that_is_only_the_line(void) {
    struct shebang s;
    KTEST_CHECK(parse("#!/bin/sh", &s) == KERR_OK && strcmp(s.interp, "/bin/sh") == 0);
}

static void test_not_a_script(void) {
    struct shebang s;
    KTEST_CHECK(!shebang_is_script((const uint8_t *)"\x7f" "ELF", 4));
    KTEST_CHECK(parse("#/bin/sh\n", &s) == KERR_NOEXEC);
    KTEST_CHECK(parse("#!", &s) == KERR_NOEXEC);
    KTEST_CHECK(parse("#!   \n", &s) == KERR_NOEXEC);
    KTEST_CHECK(!shebang_is_script(NULL, 0));
}

static void test_relative_interpreter_refused(void) {
    struct shebang s;
    KTEST_CHECK(parse("#!sh\n", &s) == KERR_NOEXEC);
    KTEST_CHECK(parse("#!./run\n", &s) == KERR_NOEXEC);
}

static void test_carriage_return_stays_in_the_name(void) {
    struct shebang s;
    KTEST_CHECK(parse("#!/bin/sh\r\n", &s) == KERR_OK);
    KTEST_CHECK(strcmp(s.interp, "/bin/sh\r") == 0); /* as Linux: the file is then not found */
}

static void test_out_untouched_on_refusal(void) {
    struct shebang s;
    memset(&s, 0x55, sizeof s);
    KTEST_CHECK(parse("#!relative\n", &s) == KERR_NOEXEC);
    KTEST_CHECK((uint8_t)s.interp[0] == 0x55u);
}

int main(void) {
    KTEST_RUN(test_interpreter_alone);
    KTEST_RUN(test_blanks_and_one_argument);
    KTEST_RUN(test_a_file_that_is_only_the_line);
    KTEST_RUN(test_not_a_script);
    KTEST_RUN(test_relative_interpreter_refused);
    KTEST_RUN(test_carriage_return_stays_in_the_name);
    KTEST_RUN(test_out_untouched_on_refusal);
    return ktest_failures();
}
