/* The `#!` parser against a hostile script — Rule 25.
 *
 * A script is a file any user can write, and `execve` reads its first line
 * in the kernel before any check of what it names. The classes are the ones
 * `binfmt_script` has had: a line with no end (Linux read past its 128-byte
 * buffer until 5.0 required the newline), an interpreter or argument longer
 * than the copy it lands in, and a NUL that splits what one layer sees from
 * what the next does. Each input sits right before a PROT_NONE page, so a
 * read one byte past it faults the test instead of passing by luck. */
#include "core/shebang.h"

#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "core/errno.h"
#include "ktest.h"

/* `len` bytes of `fill` ending exactly at a PROT_NONE page. */
static uint8_t *guarded(uint32_t len, uint8_t fill) {
    long page = sysconf(_SC_PAGESIZE);
    uint32_t pages = (len + (uint32_t)page - 1u) / (uint32_t)page + 1u;
    uint8_t *base = mmap(NULL, (size_t)pages * (size_t)page, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    uint8_t *guard = base + (size_t)(pages - 1u) * (size_t)page;
    mprotect(guard, (size_t)page, PROT_NONE);
    memset(guard - len, fill, len);
    return guard - len;
}

static int parse_at(const uint8_t *p, uint32_t len) {
    struct shebang s;
    return shebang_parse(p, len, &s);
}

static void test_a_line_that_never_ends(void) {
    uint8_t *p = guarded(4096u, 'a');
    p[0] = '#', p[1] = '!', p[2] = '/';
    KTEST_CHECK(parse_at(p, 4096u) == KERR_NOEXEC); /* no newline in the first 256 */
}

static void test_a_line_ending_at_the_file_end_is_read_no_further(void) {
    uint8_t *p = guarded(9u, 'x');
    memcpy(p, "#!/bin/sh", 9);
    KTEST_CHECK(parse_at(p, 9u) == KERR_OK);
}

static void test_an_interpreter_longer_than_its_copy(void) {
    uint8_t *p = guarded(200u, 'b');
    p[0] = '#', p[1] = '!', p[2] = '/';
    p[199] = '\n';
    KTEST_CHECK(parse_at(p, 200u) == KERR_NAMETOOLONG);
}

static void test_an_argument_longer_than_its_copy(void) {
    uint8_t *p = guarded(220u, 'c');
    memcpy(p, "#!/bin/sh ", 10);
    p[219] = '\n';
    KTEST_CHECK(parse_at(p, 220u) == KERR_NAMETOOLONG);
}

static void test_a_nul_inside_the_line(void) {
    uint8_t *p = guarded(16u, ' ');
    memcpy(p, "#!/bin/sh\0-c x\n", 15);
    KTEST_CHECK(parse_at(p, 16u) == KERR_NOEXEC);
}

static void test_tiny_and_empty_inputs(void) {
    uint8_t *p = guarded(2u, '#');
    p[1] = '!';
    KTEST_CHECK(parse_at(p, 2u) == KERR_NOEXEC);
    KTEST_CHECK(parse_at(p, 1u) == KERR_NOEXEC);
    KTEST_CHECK(parse_at(p, 0u) == KERR_NOEXEC);
}

int main(void) {
    KTEST_RUN(test_a_line_that_never_ends);
    KTEST_RUN(test_a_line_ending_at_the_file_end_is_read_no_further);
    KTEST_RUN(test_an_interpreter_longer_than_its_copy);
    KTEST_RUN(test_an_argument_longer_than_its_copy);
    KTEST_RUN(test_a_nul_inside_the_line);
    KTEST_RUN(test_tiny_and_empty_inputs);
    return ktest_failures();
}
