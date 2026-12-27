#include "core/spacelog.h"

#include <string.h>

#include "ktest.h"

static void note(uint32_t pid, uint32_t nr, uint64_t at, uint64_t bytes, uint64_t more, int64_t result) {
    struct spacelog_entry e = {.pid = pid, .nr = nr, .tid = pid, .at = at, .bytes = bytes, .more = more, .result = result,
                               .fd = -1};
    spacelog_note(&e);
}

static void test_only_address_space_calls_are_kept(void) {
    KTEST_CHECK(spacelog_keeps(SPACELOG_MMAP) && spacelog_keeps(SPACELOG_MUNMAP) && spacelog_keeps(SPACELOG_MREMAP));
    KTEST_CHECK(spacelog_keeps(SPACELOG_MPROTECT) && spacelog_keeps(SPACELOG_MADVISE) && spacelog_keeps(SPACELOG_BRK));
    KTEST_CHECK(!spacelog_keeps(63u) && !spacelog_keeps(64u));
    KTEST_CHECK(strcmp(spacelog_name(SPACELOG_MREMAP), "mremap") == 0 && strcmp(spacelog_name(1u), "?") == 0);
}

static void test_a_mapping_is_found_by_where_it_was_put(void) {
    struct spacelog_entry out[4];
    spacelog_clear();
    note(7, SPACELOG_MMAP, 0, 0x3000, 3, 0x10000);
    KTEST_CHECK(spacelog_about(7, 0x10000, out, 4) == 1u && out[0].nr == SPACELOG_MMAP);
    KTEST_CHECK(spacelog_about(7, 0x12fff, out, 4) == 1u);
    KTEST_CHECK(spacelog_about(7, 0x13000, out, 4) == 0u);
    KTEST_CHECK(spacelog_about(7, 0xffff, out, 4) == 0u);
}

static void test_another_process_and_a_failed_call_reach_nothing(void) {
    struct spacelog_entry out[4];
    spacelog_clear();
    note(7, SPACELOG_MUNMAP, 0x10000, 0x1000, 0, -22);
    note(8, SPACELOG_MUNMAP, 0x10000, 0x1000, 0, 0);
    KTEST_CHECK(spacelog_about(7, 0x10000, out, 4) == 0u);
    KTEST_CHECK(spacelog_about(8, 0x10000, out, 4) == 1u);
}

static void test_a_move_is_found_at_both_places(void) {
    struct spacelog_entry out[4];
    spacelog_clear();
    note(7, SPACELOG_MREMAP, 0x10000, 0x1000, 0x4000, 0x80000);
    note(7, SPACELOG_BRK, 0x10000, 0, 0, 0x10000);
    KTEST_CHECK(spacelog_about(7, 0x10800, out, 4) == 1u);
    KTEST_CHECK(spacelog_about(7, 0x83fff, out, 4) == 1u);
    KTEST_CHECK(spacelog_about(7, 0x84000, out, 4) == 0u);
}

static void test_the_latest_are_given_oldest_first(void) {
    struct spacelog_entry out[2];
    spacelog_clear();
    note(7, SPACELOG_MMAP, 0, 0x1000, 3, 0x10000);
    note(7, SPACELOG_MPROTECT, 0x10000, 0x1000, 0, 0);
    note(7, SPACELOG_MUNMAP, 0x10000, 0x1000, 0, 0);
    KTEST_CHECK(spacelog_about(7, 0x10000, out, 2) == 2u);
    KTEST_CHECK(out[0].nr == SPACELOG_MPROTECT && out[1].nr == SPACELOG_MUNMAP);
}

static void test_a_neighbour_is_found_within_the_margin(void) {
    struct spacelog_entry out[4];
    spacelog_clear();
    note(7, SPACELOG_MUNMAP, 0x20000, 0x1000, 0, 0);
    note(7, SPACELOG_MUNMAP, 0x8000, 0x1000, 0, 0);
    KTEST_CHECK(spacelog_about(7, 0x10000, out, 4) == 0u);
    KTEST_CHECK(spacelog_near(7, 0x10000, 0x10000, out, 4) == 2u);
    KTEST_CHECK(spacelog_near(7, 0x10000, 0xffff, out, 4) == 1u && out[0].at == 0x8000u);
    KTEST_CHECK(spacelog_near(7, 0x10000, 0x6fff, out, 4) == 0u);
    KTEST_CHECK(spacelog_near(7, 0x10000, 0x7001, out, 4) == 1u);
}

static void test_the_latest_of_a_process_whatever_they_named(void) {
    struct spacelog_entry out[2];
    spacelog_clear();
    note(7, SPACELOG_MMAP, 0, 0x1000, 3, 0x10000);
    note(8, SPACELOG_MMAP, 0, 0x1000, 3, 0x50000);
    note(7, SPACELOG_BRK, 0x900000, 0, 0, 0x900000);
    note(7, SPACELOG_MUNMAP, 0x70000, 0x1000, 0, -22);
    KTEST_CHECK(spacelog_latest(7, out, 2) == 2u);
    KTEST_CHECK(out[0].nr == SPACELOG_BRK && out[1].nr == SPACELOG_MUNMAP);
    KTEST_CHECK(spacelog_latest(8, out, 2) == 1u && spacelog_latest(9, out, 2) == 0u);
}

static void test_kinds_are_counted_the_commonest_first(void) {
    struct spacelog_count out[2];
    spacelog_clear();
    note(7, SPACELOG_MMAP, 0, 0x21000, 3, 0x10000);
    note(7, SPACELOG_MUNMAP, 0x10000, 0x21000, 0, 0);
    note(7, SPACELOG_MMAP, 0, 0x21000, 3, 0x10000);
    note(7, SPACELOG_MMAP, 0, 0x5000, 3, -12);
    note(8, SPACELOG_MMAP, 0, 0x21000, 3, 0x10000);
    KTEST_CHECK(spacelog_counts(out, 2) == 2u);
    KTEST_CHECK(out[0].pid == 7u && out[0].nr == SPACELOG_MMAP && out[0].bytes == 0x21000u && out[0].times == 2u);
    KTEST_CHECK(out[1].times == 1u);
}

static void test_a_mapping_of_a_file_is_a_kind_of_its_own(void) {
    struct spacelog_count out[4];
    struct spacelog_entry of_a_device = {.pid = 7, .nr = SPACELOG_MMAP, .bytes = 0x9000, .result = 0x20000, .fd = 5};
    spacelog_clear();
    note(7, SPACELOG_MMAP, 0, 0x9000, 3, 0x10000);
    spacelog_note(&of_a_device);
    spacelog_note(&of_a_device);
    KTEST_CHECK(spacelog_counts(out, 4) == 2u);
    KTEST_CHECK(out[0].of_a_file && out[0].times == 2u && !out[1].of_a_file);
}

static void test_the_ring_forgets_the_oldest(void) {
    struct spacelog_entry out[4];
    spacelog_clear();
    note(7, SPACELOG_MMAP, 0, 0x1000, 3, 0x10000);
    for (uint32_t i = 0; i < SPACELOG_ENTRIES; i++) {
        note(9, SPACELOG_MADVISE, 0x900000, 0x1000, 4, 0);
    }
    KTEST_CHECK(spacelog_about(7, 0x10000, out, 4) == 0u);
    KTEST_CHECK(spacelog_about(9, 0x900000, out, 4) == 4u);
}

int main(void) {
    KTEST_RUN(test_only_address_space_calls_are_kept);
    KTEST_RUN(test_a_mapping_is_found_by_where_it_was_put);
    KTEST_RUN(test_another_process_and_a_failed_call_reach_nothing);
    KTEST_RUN(test_a_move_is_found_at_both_places);
    KTEST_RUN(test_the_latest_are_given_oldest_first);
    KTEST_RUN(test_a_neighbour_is_found_within_the_margin);
    KTEST_RUN(test_the_latest_of_a_process_whatever_they_named);
    KTEST_RUN(test_kinds_are_counted_the_commonest_first);
    KTEST_RUN(test_a_mapping_of_a_file_is_a_kind_of_its_own);
    KTEST_RUN(test_the_ring_forgets_the_oldest);
    return ktest_failures();
}
