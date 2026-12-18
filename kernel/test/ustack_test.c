/* The state a program starts in, on the host: the 64-bit layout a C or Go
 * runtime walks before main.
 *
 * Replaces the ARM project's 32-bit version, which no target built. The
 * case that matters now is the environment: the builder kept each string's
 * address in a 32-entry array, which capped arguments and variables at 32;
 * it recomputes them now, so a long environment must come out whole.
 */
#include "core/ustack.h"

#include <stdio.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define TOP 0x3fff000000ull
#define LEN 65536u

static uint8_t buf[LEN];

static uint64_t word_at(uint64_t uaddr) {
    uint64_t v = 0;
    for (uint32_t i = 0; i < 8u; i++) {
        v |= (uint64_t)buf[uaddr - (TOP - LEN) + i] << (8u * i);
    }
    return v;
}

static const char *str_at(uint64_t uaddr) {
    return (const char *)&buf[uaddr - (TOP - LEN)];
}

static const char *const argv[] = {"/init", "-v"};
static const char *const envp[] = {"HOME=/", "TERM=linux"};
static const struct auxv_pair aux[] = {{AT_PAGESZ, 4096}, {AT_HWCAP, 0x1234}};

static struct ustack_args args(void) {
    struct ustack_args a = {.argv = argv, .argc = 2, .envp = envp, .envc = 2, .auxv = aux,
                            .nauxv = 2, .execfn = "/init"};
    for (int i = 0; i < 16; i++) {
        a.random[i] = (uint8_t)(i * 7);
    }
    return a;
}

/* Walks the built stack the way a runtime does. */
static void test_layout_matches_linux(void) {
    struct ustack_args a = args();
    virt_t sp;
    uint32_t used;
    uint64_t p;
    KTEST_CHECK(ustack_build(buf, LEN, TOP, &a, &sp, &used) == KERR_OK);
    KTEST_CHECK(sp % 16 == 0 && sp == TOP - used);
    KTEST_CHECK(word_at(sp) == 2);
    KTEST_CHECK_STR(str_at(word_at(sp + 8)), "/init");
    KTEST_CHECK_STR(str_at(word_at(sp + 16)), "-v");
    KTEST_CHECK(word_at(sp + 24) == 0);
    KTEST_CHECK_STR(str_at(word_at(sp + 32)), "HOME=/");
    KTEST_CHECK_STR(str_at(word_at(sp + 40)), "TERM=linux");
    KTEST_CHECK(word_at(sp + 48) == 0);
    p = sp + 56;
    KTEST_CHECK(word_at(p) == AT_PAGESZ && word_at(p + 8) == 4096);
    KTEST_CHECK(word_at(p + 16) == AT_HWCAP && word_at(p + 24) == 0x1234);
    KTEST_CHECK(word_at(p + 32) == AT_RANDOM && buf[word_at(p + 40) - (TOP - LEN) + 15] == 105);
    KTEST_CHECK(word_at(p + 48) == AT_EXECFN);
    KTEST_CHECK_STR(str_at(word_at(p + 56)), "/init");
    KTEST_CHECK(word_at(p + 64) == AT_NULL && word_at(p + 72) == 0);
}

/* 200 variables: past the old 32, each one where its pointer says. */
static void test_a_long_environment_comes_out_whole(void) {
    static char names[200][16];
    static const char *many[200];
    struct ustack_args a = args();
    virt_t sp;
    uint32_t used;
    for (uint32_t i = 0; i < 200u; i++) {
        (void)snprintf(names[i], sizeof names[i], "V%u=%u", i, i * 3u);
        many[i] = names[i];
    }
    a.envp = many;
    a.envc = 200;
    KTEST_CHECK(ustack_build(buf, LEN, TOP, &a, &sp, &used) == KERR_OK);
    KTEST_CHECK_STR(str_at(word_at(sp + 8)), "/init");
    for (uint32_t i = 0; i < 200u; i++) {
        KTEST_CHECK(strcmp(str_at(word_at(sp + 32 + 8u * i)), names[i]) == 0);
    }
    KTEST_CHECK(word_at(sp + 32 + 8u * 200u) == 0);
}

static void test_too_small_is_refused(void) {
    struct ustack_args a = args();
    virt_t sp;
    uint32_t used;
    KTEST_CHECK(ustack_build(buf, 64, TOP, &a, &sp, &used) == KERR_NOMEM);
}

static void test_limits(void) {
    struct ustack_args a = args();
    virt_t sp;
    uint32_t used;
    a.argc = USTACK_MAX_STRINGS + 1u;
    KTEST_CHECK(ustack_build(buf, LEN, TOP, &a, &sp, &used) == KERR_INVAL);
    a = args();
    a.nauxv = USTACK_MAX_AUXV;
    KTEST_CHECK(ustack_build(buf, LEN, TOP, &a, &sp, &used) == KERR_INVAL);
}

static void test_no_args(void) {
    struct ustack_args a = args();
    virt_t sp;
    uint32_t used;
    a.argc = 0;
    a.envc = 0;
    KTEST_CHECK(ustack_build(buf, LEN, TOP, &a, &sp, &used) == KERR_OK);
    KTEST_CHECK(word_at(sp) == 0 && word_at(sp + 8) == 0 && word_at(sp + 16) == 0);
}

int main(void) {
    KTEST_RUN(test_layout_matches_linux);
    KTEST_RUN(test_a_long_environment_comes_out_whole);
    KTEST_RUN(test_too_small_is_refused);
    KTEST_RUN(test_limits);
    KTEST_RUN(test_no_args);
    return ktest_failures();
}
