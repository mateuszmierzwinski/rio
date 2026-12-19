/* Names for addresses (core/ksyms.h). */
#include "core/ksyms.h"

#include <string.h>

#include "ktest.h"

#define BASE 0xffffffc000200000ull

static const struct ksym entries[] = {{0x40, 0}, {0x100, 6}, {0x180, 11}};
static const struct ksyms table = {BASE, 0x200, 3, entries, "start\0main\0last"};

static bool is(uint64_t address, const char *want, uint32_t into) {
    const char *name = "";
    uint32_t offset = 0;
    return ksyms_find(&table, address, &name, &offset) && strcmp(name, want) == 0 && offset == into;
}

static bool none(const struct ksyms *t, uint64_t address) {
    const char *name = "untouched";
    uint32_t offset = 7;
    return !ksyms_find(t, address, &name, &offset) && strcmp(name, "untouched") == 0 && offset == 7;
}

static void each_function_from_its_first_byte_to_its_last(void) {
    KTEST_CHECK(is(BASE + 0x40, "start", 0) && is(BASE + 0xff, "start", 0xbf));
    KTEST_CHECK(is(BASE + 0x100, "main", 0) && is(BASE + 0x17f, "main", 0x7f));
    KTEST_CHECK(is(BASE + 0x180, "last", 0) && is(BASE + 0x1ff, "last", 0x7f));
}

static void nothing_outside_the_code(void) {
    KTEST_CHECK(none(&table, BASE + 0x3f)); /* before the first function */
    KTEST_CHECK(none(&table, BASE + 0x200));
    KTEST_CHECK(none(&table, BASE - 1) && none(&table, 0) && none(&table, UINT64_MAX));
    KTEST_CHECK(none(&table, BASE + 0x100000100ull)); /* not cut to 32 bits */
}

static void an_empty_table_knows_nothing(void) {
    struct ksyms empty = table;
    empty.count = 0;
    KTEST_CHECK(none(&empty, BASE + 0x100));
}

int main(void) {
    KTEST_RUN(each_function_from_its_first_byte_to_its_last);
    KTEST_RUN(nothing_outside_the_code);
    KTEST_RUN(an_empty_table_knows_nothing);
    return ktest_failures();
}
