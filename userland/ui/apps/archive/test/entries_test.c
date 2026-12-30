#include <stdio.h>
#include <string.h>

#include "check.h"
#include "entries.h"

static bool add(struct entries *list, const char *name, const char *link, uint64_t size) {
    const struct entry_fields fields = {.name = name, .link = link, .size = size, .time = 7, .type = link != NULL ? ENTRY_LINK : ENTRY_FILE};
    return entries_add(list, &fields);
}

static void test_entries_are_kept(void) {
    struct entries list;
    entries_init(&list);
    CHECK(add(&list, "a.txt", NULL, 10));
    CHECK(add(&list, "dir/b", "../a.txt", 0));
    CHECK(list.n == 2 && list.more == 0 && list.unpacked == 10 && entries_total(&list) == 2);
    CHECK(strcmp(entries_name(&list, 0), "a.txt") == 0 && strcmp(entries_link(&list, 0), "") == 0);
    CHECK(strcmp(entries_name(&list, 1), "dir/b") == 0 && strcmp(entries_link(&list, 1), "../a.txt") == 0);
    CHECK(list.e[1].type == ENTRY_LINK && list.e[0].time == 7);
    CHECK(strcmp(entries_name(&list, 2), "") == 0 && strcmp(entries_link(&list, 9), "") == 0);
    entries_free(&list);
    CHECK(list.n == 0 && list.e == NULL && list.text == NULL);
}

static void test_refused_entries_change_nothing(void) {
    struct entries list;
    char longest[ENTRY_NAME_MAX + 1];
    memset(longest, 'x', ENTRY_NAME_MAX);
    longest[ENTRY_NAME_MAX] = '\0';
    entries_init(&list);
    CHECK(!add(&list, "", NULL, 5));
    CHECK(!add(&list, NULL, NULL, 5));
    CHECK(!add(&list, longest, NULL, 5));
    CHECK(!add(&list, "ok", longest, 5));
    CHECK(list.n == 0 && list.more == 0 && list.unpacked == 0);
    longest[ENTRY_NAME_MAX - 1u] = '\0';
    CHECK(add(&list, longest, NULL, 5) && list.n == 1);
    entries_free(&list);
}

static void test_past_the_bound_entries_are_counted(void) {
    struct entries list;
    char name[32];
    entries_init(&list);
    for (uint32_t i = 0; i < ENTRIES_MAX + 25u; i++) {
        snprintf(name, sizeof name, "f%u", (unsigned)i);
        CHECK(add(&list, name, NULL, 2) == (i < ENTRIES_MAX));
    }
    CHECK(list.n == ENTRIES_MAX && list.more == 25 && entries_total(&list) == ENTRIES_MAX + 25u);
    CHECK(list.unpacked == 2ull * (ENTRIES_MAX + 25u));
    CHECK(strcmp(entries_name(&list, ENTRIES_MAX - 1u), "f19999") == 0);
    entries_free(&list);
}

static void test_the_text_is_bounded(void) {
    struct entries list;
    char name[ENTRY_NAME_MAX];
    uint32_t kept = 0;
    memset(name, 'n', sizeof name - 1u);
    name[sizeof name - 1u] = '\0';
    entries_init(&list);
    for (uint32_t i = 0; i < 12000u; i++) {
        kept += add(&list, name, name, 0) ? 1u : 0u;
    }
    CHECK(kept < 12000u && kept == list.n && list.more == 12000u - kept);
    CHECK(list.used <= ENTRIES_TEXT_MAX);
    entries_free(&list);
}

static void test_sizes_stop_at_the_largest_number(void) {
    struct entries list;
    entries_init(&list);
    CHECK(add(&list, "a", NULL, UINT64_MAX - 1u));
    CHECK(add(&list, "b", NULL, 5));
    CHECK(list.unpacked == UINT64_MAX);
    entries_free(&list);
}

int main(void) {
    RUN(test_entries_are_kept);
    RUN(test_refused_entries_change_nothing);
    RUN(test_past_the_bound_entries_are_counted);
    RUN(test_the_text_is_bounded);
    RUN(test_sizes_stop_at_the_largest_number);
    return check_failures != 0;
}
