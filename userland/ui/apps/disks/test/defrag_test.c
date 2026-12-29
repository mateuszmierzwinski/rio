/* defrag: the kernel's texts taken, and a file's runs marked on the grid. */
#include <stdio.h>
#include <string.h>

#include "defrag.h"

static int failures;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static struct defrag_map map;

static void a_map_of(char digit) {
    static char text[DEFRAG_CELLS + 64];
    int n = snprintf(text, sizeof text, "blocks 672000 cells %u\n", DEFRAG_CELLS);
    memset(text + n, digit, DEFRAG_CELLS);
    text[n + (int)DEFRAG_CELLS] = '\n', text[n + (int)DEFRAG_CELLS + 1] = '\0';
    memset(&map, 0, sizeof map);
    CHECK(defrag_map_take(&map, text));
}

static void test_the_map_is_taken(void) {
    a_map_of('7');
    CHECK(map.blocks == 672000 && map.level[0] == 7 && map.level[DEFRAG_CELLS - 1u] == 7);
    CHECK(!defrag_map_take(&map, "error -5\n") && !defrag_map_take(&map, "blocks 10 cells 4\n0000\n"));
    CHECK(!defrag_map_take(&map, "blocks 10 cells 672\n0000\n")); /* too few digits */
    CHECK(map.blocks == 672000);                                  /* a refused text changes nothing */
}

static void test_a_files_runs_are_taken_and_marked(void) {
    struct defrag_runs r, one;
    a_map_of('3'); /* 1000 blocks a cell */
    CHECK(defrag_runs_take(&r, "runs 3 blocks 672000\n500 100\n2000 1500\n671999 1\n"));
    CHECK(r.count == 3 && r.kept == 3 && r.run[1].first == 2000 && r.run[1].blocks == 1500);
    CHECK(!defrag_runs_take(&one, "error -2\n") && one.count == 0);
    defrag_mark_runs(&map, &r, DEFRAG_READING);
    CHECK(map.mark[0] == DEFRAG_READING && map.mark[1] == DEFRAG_PLAIN);         /* 500..599: cell 0 */
    CHECK(map.mark[2] == DEFRAG_READING && map.mark[3] == DEFRAG_READING && map.mark[4] == DEFRAG_PLAIN); /* 2000..3499 */
    CHECK(map.mark[DEFRAG_CELLS - 1u] == DEFRAG_READING);                         /* the last block */
    defrag_remark(&map, DEFRAG_READING, DEFRAG_PLAIN);
    CHECK(map.mark[0] == DEFRAG_PLAIN && map.mark[2] == DEFRAG_PLAIN);
    CHECK(defrag_runs_take(&one, "runs 1 blocks 672000\n10000 1601\n"));
    defrag_mark_runs(&map, &one, DEFRAG_WRITING);
    defrag_remark(&map, DEFRAG_WRITING, DEFRAG_MOVED);
    CHECK(map.mark[10] == DEFRAG_MOVED && map.mark[11] == DEFRAG_MOVED && map.mark[12] == DEFRAG_PLAIN);
    CHECK(defrag_worth(&r) && !defrag_worth(&one));
    CHECK(defrag_better(&r, &one) && !defrag_better(&one, &r) && !defrag_better(&one, &one));
}

static void test_more_runs_than_are_kept(void) {
    struct defrag_runs r;
    CHECK(defrag_runs_take(&r, "runs 900 blocks 1000\n1 1\n3 1\n")); /* the kernel listed only the first */
    CHECK(r.count == 900 && r.kept == 2 && defrag_worth(&r));
}

int main(void) {
    test_the_map_is_taken();
    test_a_files_runs_are_taken_and_marked();
    test_more_runs_than_are_kept();
    if (failures == 0) {
        printf("defrag_test: every check passed\n");
    }
    return failures == 0 ? 0 : 1;
}
