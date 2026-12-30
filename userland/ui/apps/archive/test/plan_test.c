#include <stdio.h>
#include <string.h>

#include "check.h"
#include "plan.h"

static void add(struct entries *list, const char *name, const char *link, uint64_t size) {
    const struct entry_fields fields = {.name = name, .link = link, .size = size, .type = link != NULL ? ENTRY_LINK : ENTRY_FILE};
    (void)entries_add(list, &fields);
}

static void test_what_is_wanted(void) {
    static const char *const only[] = {"a", "dir/sub"};
    CHECK(plan_wants("anything", NULL, 0));
    CHECK(plan_wants("a", only, 2) && plan_wants("a/b", only, 2) && plan_wants("dir/sub/x/y", only, 2));
    CHECK(!plan_wants("ab", only, 2) && !plan_wants("dir", only, 2) && !plan_wants("dir/subway", only, 2) && !plan_wants("", only, 2));
}

static void test_a_plain_archive(void) {
    struct entries list;
    struct plan p;
    static const char *const only[] = {"dir"};
    entries_init(&list);
    add(&list, "a.txt", NULL, 10);
    add(&list, "dir/b.txt", NULL, 20);
    add(&list, "dir/ok", "b.txt", 0);
    plan_make(&p, &list, NULL, 0);
    CHECK(!plan_refused(&p) && p.wanted == 3 && p.unpacked == 30 && p.lefts == 0);
    plan_make(&p, &list, only, 1);
    CHECK(p.wanted == 2 && p.unpacked == 20);
    entries_free(&list);
}

static void test_links_pointing_outside_are_left_out(void) {
    struct entries list;
    struct plan p;
    const char *names[PLAN_LEFT_MAX];
    entries_init(&list);
    add(&list, "a.txt", NULL, 10);
    add(&list, "abs", "/etc/passwd", 0);
    add(&list, "dir/up", "../../outside", 0);
    add(&list, "dir/fine", "../a.txt", 0);
    plan_make(&p, &list, NULL, 0);
    CHECK(!plan_refused(&p) && p.wanted == 2 && p.lefts == 2);
    CHECK(plan_left_names(&p, &list, names) == 2 && strcmp(names[0], "abs") == 0 && strcmp(names[1], "dir/up") == 0);
    entries_free(&list);
}

static void test_too_many_such_links_refuse(void) {
    struct entries list;
    struct plan p;
    char name[16];
    entries_init(&list);
    for (uint32_t i = 0; i < PLAN_LEFT_MAX + 1u; i++) {
        snprintf(name, sizeof name, "l%u", (unsigned)i);
        add(&list, name, "/etc", 0);
    }
    plan_make(&p, &list, NULL, 0);
    CHECK(p.lefts == PLAN_LEFT_MAX && p.too_many_links && plan_refused(&p));
    entries_free(&list);
}

static void test_a_bad_name_refuses(void) {
    struct entries list;
    struct plan p;
    static const char *const only[] = {"good"};
    entries_init(&list);
    add(&list, "good", NULL, 1);
    add(&list, "x/../../evil", NULL, 1);
    add(&list, "/abs", NULL, 1);
    plan_make(&p, &list, NULL, 0);
    CHECK(plan_refused(&p) && p.bad_name && p.bad_entry == 1 && p.why == NAME_CLIMBS);
    plan_make(&p, &list, only, 1); /* not among what is wanted: not this plan's to refuse */
    CHECK(!plan_refused(&p) && p.wanted == 1);
    entries_free(&list);
}

static void test_uncounted_entries_count_for_everything(void) {
    struct entries list;
    struct plan p;
    static const char *const only[] = {"a"};
    entries_init(&list);
    add(&list, "a", NULL, 10);
    list.more = 5, list.unpacked = 1000;
    plan_make(&p, &list, NULL, 0);
    CHECK(p.wanted == 6 && p.unpacked == 1000);
    plan_make(&p, &list, only, 1);
    CHECK(p.wanted == 1 && p.unpacked == 10);
    entries_free(&list);
}

static void test_one_thing_at_the_top(void) {
    struct entries list;
    entries_init(&list);
    CHECK(!plan_one_at_the_top(&list)); /* nothing at all */
    add(&list, "photos", NULL, 0);
    add(&list, "photos/a.jpg", NULL, 1);
    add(&list, "photos/raw/b.dng", NULL, 1);
    CHECK(plan_one_at_the_top(&list));
    add(&list, "photos2/c", NULL, 1);
    CHECK(!plan_one_at_the_top(&list));
    entries_free(&list);
    entries_init(&list);
    add(&list, "single.txt", NULL, 1);
    CHECK(plan_one_at_the_top(&list));
    list.more = 1; /* what was not kept may be anywhere */
    CHECK(!plan_one_at_the_top(&list));
    entries_free(&list);
}

int main(void) {
    RUN(test_what_is_wanted);
    RUN(test_a_plain_archive);
    RUN(test_links_pointing_outside_are_left_out);
    RUN(test_too_many_such_links_refuse);
    RUN(test_a_bad_name_refuses);
    RUN(test_uncounted_entries_count_for_everything);
    RUN(test_one_thing_at_the_top);
    return check_failures != 0;
}
