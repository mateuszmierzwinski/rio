/* The walk of a stack (core/unwind.h), on a stack made of words. */
#include "core/unwind.h"

#include <string.h>

#include "ktest.h"

#define STACK 0x10000ull /* the address of word 0 */
#define WORDS 9000u
#define TRAP_RETURN 0x7777ull

static uint64_t words[WORDS];
static uint64_t seen[64];
static uint32_t count, exact_ones, reads;
static struct unwind_at interrupted;
static bool user;

static bool read_word(void *self, uint64_t address, uint64_t *value) {
    (void)self;
    reads++;
    if (address < STACK || address >= STACK + sizeof words || address % 8u != 0) {
        return false;
    }
    *value = words[(address - STACK) / 8u];
    return true;
}

static bool trap(void *self, uint64_t frame, struct unwind_at *at) {
    (void)self;
    (void)frame;
    *at = interrupted;
    return !user;
}

static bool is_trap_return(void *self, uint64_t pc) {
    (void)self;
    return pc == TRAP_RETURN;
}

static void visit(void *self, uint64_t pc, bool exact) {
    (void)self;
    if (count < 64u) {
        seen[count] = pc;
    }
    count++;
    exact_ones += exact ? 1u : 0u;
}

static const struct unwind_ports ports = {NULL, read_word, trap, is_trap_return, visit};

/* Puts a record below fp. */
static void record(uint64_t fp, uint64_t ra, uint64_t next) {
    words[(fp - 8u - STACK) / 8u] = ra;
    words[(fp - 16u - STACK) / 8u] = next;
}

static uint32_t walk(uint64_t pc, uint64_t fp) {
    count = exact_ones = reads = 0;
    return unwind_walk((struct unwind_at){pc, fp}, STACK, &ports);
}

static void the_callers_in_order(void) {
    memset(words, 0, sizeof words);
    record(STACK + 0x40, 0x101, STACK + 0x80);
    record(STACK + 0x80, 0x102, STACK + 0x100);
    record(STACK + 0x100, 0x103, 0);
    KTEST_CHECK(walk(0, STACK + 0x40) == 3 && count == 3 && exact_ones == 0);
    KTEST_CHECK(seen[0] == 0x101 && seen[1] == 0x102 && seen[2] == 0x103);
    KTEST_CHECK(walk(0x99, STACK + 0x40) == 4 && seen[0] == 0x99 && exact_ones == 1);
}

static void through_a_trap_to_what_it_interrupted(void) {
    memset(words, 0, sizeof words);
    record(STACK + 0x40, TRAP_RETURN, 0xdead);
    record(STACK + 0x200, 0x201, 0);
    interrupted = (struct unwind_at){0x200, STACK + 0x200};
    user = false;
    KTEST_CHECK(walk(0, STACK + 0x40) == 3 && seen[1] == 0x200 && seen[2] == 0x201);
    user = true;
    KTEST_CHECK(walk(0, STACK + 0x40) == 1);
    user = false;
}

/* Whatever is on a broken stack: the walk ends, and reads nothing it should
 * not have. */
static void a_broken_stack_ends_the_walk(void) {
    static const uint64_t bad[] = {0, 8, STACK, STACK + 8, STACK + 0x48, STACK + 0x40, STACK + 0x30,
                                   STACK + UNWIND_STACK + 16u, UINT64_MAX, UINT64_MAX - 15u};
    memset(words, 0, sizeof words);
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        record(STACK + 0x40, 0x101, bad[i]);
        KTEST_CHECK(walk(0, STACK + 0x40) == 1 && reads == 2);
        KTEST_CHECK(i == 5 || walk(0, bad[i]) == 0);
    }
    record(STACK + 0x40, TRAP_RETURN, 0); /* a trap frame that leads back here */
    interrupted = (struct unwind_at){0x300, STACK + 0x40};
    KTEST_CHECK(walk(0, STACK + 0x40) == 2);
    KTEST_CHECK(unwind_walk((struct unwind_at){0, UINT64_MAX - 15u}, UINT64_MAX - 64u, &ports) == 0);
}

static void a_deep_stack_is_cut(void) {
    memset(words, 0, sizeof words);
    for (uint64_t i = 1; i < 100u; i++) {
        record(STACK + i * 0x20u, 0x1000u + i, STACK + (i + 1u) * 0x20u);
    }
    KTEST_CHECK(walk(0, STACK + 0x20) == UNWIND_MOST && count == UNWIND_MOST);
    KTEST_CHECK(walk(0x5, STACK + 0x20) == UNWIND_MOST && count == UNWIND_MOST);
}

int main(void) {
    KTEST_RUN(the_callers_in_order);
    KTEST_RUN(through_a_trap_to_what_it_interrupted);
    KTEST_RUN(a_broken_stack_ends_the_walk);
    KTEST_RUN(a_deep_stack_is_cut);
    return ktest_failures();
}
