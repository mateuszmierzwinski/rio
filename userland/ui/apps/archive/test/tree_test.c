#include <stdio.h>
#include <string.h>

#include "check.h"
#include "tree.h"

static void add(struct entries *list, const char *name, enum entry_type type, uint64_t size, int64_t time) {
    const struct entry_fields fields = {.name = name, .size = size, .time = time, .type = type};
    (void)entries_add(list, &fields);
}

/* photos/ (an entry of its own), docs/ (only implied), and files at the top. */
static void sample(struct entries *list) {
    entries_init(list);
    add(list, "readme.txt", ENTRY_FILE, 30, 300);
    add(list, "photos", ENTRY_DIR, 0, 50);
    add(list, "photos/b.jpg", ENTRY_FILE, 2000, 200);
    add(list, "photos/a.jpg", ENTRY_FILE, 1000, 100);
    add(list, "photos/raw/x.dng", ENTRY_FILE, 5000, 400);
    add(list, "docs/notes/n.txt", ENTRY_FILE, 7, 70);
    add(list, "Zebra.txt", ENTRY_FILE, 1, 10);
    add(list, "apple.txt", ENTRY_FILE, 99, 500);
    add(list, "link", ENTRY_LINK, 0, 20);
}

static bool row_is(const struct tree *t, uint32_t row, const char *name) {
    return row < t->rows && t->row[row].length == strlen(name) && memcmp(t->row[row].name, name, strlen(name)) == 0;
}

static void test_the_top_folder(void) {
    struct entries list;
    struct tree t;
    sample(&list);
    tree_init(&t);
    CHECK(tree_show(&t, &list, "") && t.rows == 6);
    CHECK(row_is(&t, 0, "docs") && row_is(&t, 1, "photos")); /* folders first */
    CHECK(row_is(&t, 2, "apple.txt") && row_is(&t, 3, "link") && row_is(&t, 4, "readme.txt") && row_is(&t, 5, "Zebra.txt"));
    CHECK(t.row[0].type == ENTRY_DIR && t.row[0].entry == TREE_NO_ENTRY && t.row[0].size == 7 && t.row[0].inside == 1);
    CHECK(t.row[1].entry == 1 && t.row[1].size == 8000 && t.row[1].inside == 3 && t.row[1].time == 50);
    CHECK(t.row[2].entry == 7 && t.row[2].inside == 0 && t.row[3].type == ENTRY_LINK);
    tree_free(&t);
    entries_free(&list);
}

static void test_walking_in_and_out(void) {
    struct entries list;
    struct tree t;
    char path[TREE_PATH_MAX];
    sample(&list);
    tree_init(&t);
    CHECK(tree_show(&t, &list, ""));
    CHECK(!tree_enter(&t, &list, 2) && !tree_enter(&t, &list, 99)); /* a file, and no row */
    CHECK(tree_enter(&t, &list, 1) && strcmp(t.folder, "photos/") == 0 && t.rows == 3);
    CHECK(row_is(&t, 0, "raw") && row_is(&t, 1, "a.jpg") && row_is(&t, 2, "b.jpg"));
    CHECK(tree_path(&t, 1, path, sizeof path) && strcmp(path, "photos/a.jpg") == 0);
    CHECK(tree_enter(&t, &list, 0) && strcmp(t.folder, "photos/raw/") == 0 && t.rows == 1 && row_is(&t, 0, "x.dng"));
    CHECK(tree_up(&t, &list) && strcmp(t.folder, "photos/") == 0);
    CHECK(tree_up(&t, &list) && t.folder[0] == '\0' && t.rows == 6);
    CHECK(!tree_up(&t, &list));
    tree_free(&t);
    entries_free(&list);
}

static void test_sorting(void) {
    struct entries list;
    struct tree t;
    sample(&list);
    tree_init(&t);
    CHECK(tree_show(&t, &list, ""));
    tree_sort_by(&t, SORT_SIZE);
    CHECK(row_is(&t, 0, "docs") && row_is(&t, 1, "photos") && row_is(&t, 2, "link") && row_is(&t, 5, "apple.txt"));
    tree_sort_by(&t, SORT_SIZE); /* again: the other way round, folders still first */
    CHECK(t.backwards && row_is(&t, 0, "photos") && row_is(&t, 1, "docs") && row_is(&t, 2, "apple.txt"));
    tree_sort_by(&t, SORT_DATE);
    CHECK(!t.backwards && row_is(&t, 2, "Zebra.txt") && row_is(&t, 5, "apple.txt"));
    tree_sort_by(&t, SORT_KIND);
    CHECK(row_is(&t, 5, "link"));
    tree_sort_by(&t, SORT_NAME);
    CHECK(row_is(&t, 2, "apple.txt") && row_is(&t, 5, "Zebra.txt"));
    CHECK(tree_enter(&t, &list, 1) && t.sort == SORT_NAME); /* the order is kept from folder to folder */
    tree_free(&t);
    entries_free(&list);
}

static void test_odd_listings(void) {
    struct entries list;
    struct tree t;
    char small[4];
    entries_init(&list);
    tree_init(&t);
    CHECK(tree_show(&t, &list, "") && t.rows == 0); /* an empty archive */
    CHECK(!tree_up(&t, &list) && !tree_enter(&t, &list, 0) && !tree_path(&t, 0, small, sizeof small));
    add(&list, "a", ENTRY_FILE, 5, 1); /* a file and things "inside" it: one row, a folder */
    add(&list, "a/b", ENTRY_FILE, 6, 2);
    add(&list, "a//c", ENTRY_FILE, 1, 2);
    add(&list, "ab", ENTRY_FILE, 1, 2);
    CHECK(tree_show(&t, &list, "") && t.rows == 2 && row_is(&t, 0, "a") && t.row[0].type == ENTRY_DIR && t.row[0].size == 12);
    CHECK(tree_show(&t, &list, "a/") && t.rows == 1 && row_is(&t, 0, "b"));
    CHECK(tree_path(&t, 0, small, sizeof small) && !tree_path(&t, 0, small, 3));
    CHECK(!tree_show(&t, &list, "a") && t.rows == 0 && t.folder[0] == '\0'); /* no slash at its end */
    CHECK(tree_show(&t, &list, "nowhere/") && t.rows == 0);
    tree_free(&t);
    entries_free(&list);
}

static void test_a_folder_path_too_long(void) {
    struct entries list;
    struct tree t;
    static char folder[TREE_PATH_MAX + 8];
    memset(folder, 'd', sizeof folder - 2u);
    folder[sizeof folder - 2u] = '/';
    entries_init(&list);
    tree_init(&t);
    CHECK(!tree_show(&t, &list, folder));
    tree_free(&t);
    entries_free(&list);
}

int main(void) {
    RUN(test_the_top_folder);
    RUN(test_walking_in_and_out);
    RUN(test_sorting);
    RUN(test_odd_listings);
    RUN(test_a_folder_path_too_long);
    return check_failures != 0;
}
