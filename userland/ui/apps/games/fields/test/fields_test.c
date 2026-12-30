/* fields: where the mines are laid, the counts on corners and edges, an
 * area opening, winning and losing, flags, the fullest field, and the
 * best-times text against everything a file can hold. */
#include "fields.h"

#include <string.h>

#include "check.h"

/* A field under way with mines on these cells, the counts worked out here
 * by the cells around each one. */
static void field_with(struct fields *f, int32_t cols, int32_t rows, const int32_t *mine, int32_t mines) {
    int32_t around[FIELDS_AROUND];
    memset(f, 0, sizeof *f); /* by hand: fields_new refuses the smallest fields, which have no room for a first opening */
    f->cols = cols, f->rows = rows, f->struck = -1;
    f->mines = mines, f->state = FIELDS_PLAYING;
    for (int32_t i = 0; i < mines; i++) {
        f->cell[mine[i]].mine = true;
    }
    for (int32_t at = 0; at < cols * rows; at++) {
        int32_t n = fields_around(f, at, around);
        for (int32_t i = 0; i < n; i++) {
            f->cell[at].near += f->cell[around[i]].mine ? 1u : 0u;
        }
    }
}

static int32_t mines_laid(const struct fields *f) {
    int32_t n = 0;
    for (int32_t at = 0; at < f->cols * f->rows; at++) {
        n += f->cell[at].mine ? 1 : 0;
    }
    return n;
}

/* No mine on the cell first opened nor around it, the full count laid, and every cell's number right. */
static void check_a_first_opening(const struct fields_size *size, int32_t col, int32_t row, uint64_t seed) {
    struct fields f;
    struct gamekit_random r;
    int32_t around[FIELDS_AROUND], first = row * size->cols + col, n;
    gamekit_random_seed(&r, seed);
    CHECK(fields_new(&f, size->cols, size->rows, size->mines));
    fields_open(&f, col, row, &r);
    n = fields_around(&f, first, around);
    CHECK(!f.cell[first].mine && f.cell[first].open && f.cell[first].near == 0);
    for (int32_t i = 0; i < n; i++) {
        CHECK(!f.cell[around[i]].mine && f.cell[around[i]].open); /* the first opening uncovers an area */
    }
    CHECK(mines_laid(&f) == size->mines && f.opened >= n + 1);
    CHECK(f.state == FIELDS_PLAYING || f.state == FIELDS_CLEARED);
    for (int32_t at = 0; at < f.cols * f.rows; at++) {
        int32_t near = 0, k = fields_around(&f, at, around);
        for (int32_t i = 0; i < k; i++) {
            near += f.cell[around[i]].mine ? 1 : 0;
        }
        CHECK(near == (int32_t)f.cell[at].near);
    }
}

static void test_no_mine_under_or_around_the_first_opening(void) {
    for (uint32_t s = 0; s < FIELDS_SIZES; s++) {
        const struct fields_size *size = fields_size(s);
        for (uint64_t seed = 1; seed <= 40; seed++) {
            check_a_first_opening(size, 0, 0, seed);
            check_a_first_opening(size, size->cols - 1, size->rows - 1, seed);
            check_a_first_opening(size, size->cols - 1, 0, seed);
            check_a_first_opening(size, 0, size->rows / 2, seed);
            check_a_first_opening(size, size->cols / 2, size->rows / 2, seed);
            check_a_first_opening(size, (int32_t)(seed % (uint64_t)size->cols), (int32_t)(seed % (uint64_t)size->rows), seed);
        }
    }
}

static void test_the_mines_differ_from_game_to_game(void) {
    struct fields a, b;
    struct gamekit_random ra, rb;
    gamekit_random_seed(&ra, 1), gamekit_random_seed(&rb, 2);
    CHECK(fields_new(&a, 24, 15, 70) && fields_new(&b, 24, 15, 70));
    fields_open(&a, 0, 0, &ra), fields_open(&b, 0, 0, &rb);
    CHECK(memcmp(a.cell, b.cell, sizeof a.cell) != 0);
}

static void test_the_cells_around_corners_and_edges(void) {
    struct fields f;
    int32_t around[FIELDS_AROUND];
    CHECK(fields_new(&f, 5, 4, 3));
    CHECK(fields_around(&f, 0, around) == 3 && around[0] == 1 && around[1] == 5 && around[2] == 6);
    CHECK(fields_around(&f, 4, around) == 3 && fields_around(&f, 15, around) == 3 && fields_around(&f, 19, around) == 3);
    CHECK(fields_around(&f, 2, around) == 5 && fields_around(&f, 5, around) == 5); /* top edge, left edge */
    CHECK(fields_around(&f, 9, around) == 5 && fields_around(&f, 17, around) == 5); /* right edge, bottom edge */
    CHECK(fields_around(&f, 7, around) == 8);
    CHECK(fields_new(&f, 4, 1, 1) && fields_around(&f, 0, around) == 1 && fields_around(&f, 1, around) == 2); /* one row */
}

static void test_the_numbers_on_corners_and_edges(void) {
    static const int32_t mines[] = {1, 5, 6, 9, 18}; /* around the top left corner; on the right edge; near the bottom right */
    struct fields f;
    field_with(&f, 5, 4, mines, 5);
    CHECK(f.cell[0].near == 3);  /* a corner with all three of its cells mined */
    CHECK(f.cell[4].near == 1 && f.cell[19].near == 1 && f.cell[15].near == 0); /* the other corners */
    CHECK(f.cell[2].near == 2 && f.cell[10].near == 2); /* the top edge and the left edge */
    CHECK(f.cell[14].near == 2 && f.cell[12].near == 2); /* the right edge, and inside */
}

static void test_an_empty_cell_opens_its_area(void) {
    static const int32_t mine[] = {3};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 6, 1, mine, 1); /* . . 1 * 1 . */
    fields_open(&f, 0, 0, &r);
    CHECK(f.opened == 3 && f.cell[0].open && f.cell[1].open && f.cell[2].open); /* up to the number, and no further */
    CHECK(!f.cell[3].open && !f.cell[4].open && !f.cell[5].open && f.state == FIELDS_PLAYING);
    fields_open(&f, 4, 0, &r);
    CHECK(f.opened == 4 && !f.cell[5].open); /* a number opens itself alone */
}

static void test_an_area_goes_around_a_flag(void) {
    static const int32_t mine[] = {24};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 5, 5, mine, 1);
    fields_flag(&f, 2, 2);
    fields_open(&f, 0, 0, &r);
    CHECK(f.opened == 23 && !f.cell[12].open && f.state == FIELDS_PLAYING); /* the flagged cell stays shut */
    fields_flag(&f, 2, 2);
    fields_open(&f, 2, 2, &r);
    CHECK(f.state == FIELDS_CLEARED);
}

static void test_the_last_safe_cell_wins(void) {
    static const int32_t mine[] = {3};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 6, 1, mine, 1);
    fields_open(&f, 0, 0, &r);
    fields_open(&f, 4, 0, &r);
    CHECK(f.state == FIELDS_PLAYING);
    fields_open(&f, 5, 0, &r);
    CHECK(f.state == FIELDS_CLEARED && f.opened == 5 && f.struck == -1);
    fields_open(&f, 3, 0, &r); /* the game is over: the mine cannot be opened any more */
    fields_flag(&f, 3, 0);
    CHECK(f.state == FIELDS_CLEARED && !f.cell[3].open && f.flags == 0);
}

static void test_a_mine_loses(void) {
    static const int32_t mine[] = {3};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 6, 1, mine, 1);
    fields_open(&f, 5, 0, &r);
    fields_open(&f, 3, 0, &r);
    CHECK(f.state == FIELDS_LOST && f.struck == 3 && !f.cell[3].open);
    fields_open(&f, 0, 0, &r); /* nothing opens after the end */
    fields_open_around(&f, 4, 0);
    CHECK(f.opened == 2 && f.state == FIELDS_LOST);
}

static void test_flags(void) {
    static const int32_t mine[] = {3};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 6, 1, mine, 1);
    CHECK(fields_mines_left(&f) == 1);
    fields_flag(&f, 3, 0);
    fields_flag(&f, 5, 0);
    CHECK(f.flags == 2 && fields_mines_left(&f) == -1); /* more flags than mines shows below nothing */
    fields_open(&f, 3, 0, &r); /* a flag keeps its cell shut, mine or not */
    fields_open(&f, 5, 0, &r);
    CHECK(f.state == FIELDS_PLAYING && f.opened == 0);
    fields_flag(&f, 5, 0);
    CHECK(f.flags == 1 && !f.cell[5].flag);
    fields_open(&f, 0, 0, &r);
    fields_flag(&f, 0, 0); /* an open cell takes no flag */
    fields_flag(&f, 6, 0); /* nor does a cell outside the field */
    fields_flag(&f, 0, -1);
    CHECK(f.flags == 1 && !f.cell[0].flag);
}

static void test_presses_outside_the_field_do_nothing(void) {
    struct fields f;
    struct gamekit_random r = {0};
    CHECK(fields_new(&f, 10, 8, 10));
    fields_open(&f, -1, 0, &r);
    fields_open(&f, 10, 0, &r);
    fields_open(&f, 0, 8, &r);
    fields_open_around(&f, 0, -1);
    CHECK(f.state == FIELDS_READY && f.opened == 0 && mines_laid(&f) == 0);
}

static void test_a_number_with_its_flags_opens_the_rest(void) {
    static const int32_t mine[] = {0};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 3, 3, mine, 1);
    fields_open(&f, 1, 1, &r);
    CHECK(f.opened == 1);
    fields_open_around(&f, 1, 1); /* no flag yet: nothing */
    CHECK(f.opened == 1);
    fields_flag(&f, 0, 0);
    fields_open_around(&f, 1, 1);
    CHECK(f.opened == 8 && f.state == FIELDS_CLEARED);
}

static void test_a_number_with_a_wrong_flag_loses(void) {
    static const int32_t mine[] = {0};
    struct fields f;
    struct gamekit_random r = {0};
    field_with(&f, 3, 3, mine, 1);
    fields_open(&f, 1, 1, &r);
    fields_flag(&f, 2, 2);
    fields_open_around(&f, 1, 1);
    CHECK(f.state == FIELDS_LOST && f.struck == 0);
    field_with(&f, 3, 3, mine, 1);
    fields_open_around(&f, 1, 1); /* on a closed cell: nothing */
    CHECK(f.state == FIELDS_PLAYING && f.opened == 0);
}

static void test_the_fullest_field(void) {
    struct fields f;
    struct gamekit_random r;
    gamekit_random_seed(&r, 9);
    CHECK(fields_most_mines(10, 8) == 71);
    CHECK(fields_new(&f, 10, 8, 71) && !fields_new(&f, 10, 8, 72));
    fields_open(&f, 5, 4, &r); /* everything away from the opening is a mine: its area is all there is */
    CHECK(mines_laid(&f) == 71 && f.opened == 9 && f.state == FIELDS_CLEARED);
    CHECK(fields_new(&f, 10, 8, 71));
    fields_open(&f, 0, 0, &r); /* in a corner the area is four cells, and five more cells are free of mines */
    CHECK(mines_laid(&f) == 71 && !f.cell[0].mine && !f.cell[1].mine && !f.cell[10].mine && !f.cell[11].mine);
    CHECK(f.state == FIELDS_PLAYING || f.state == FIELDS_CLEARED);
    CHECK(fields_new(&f, FIELDS_COLS_MAX, FIELDS_ROWS_MAX, fields_most_mines(FIELDS_COLS_MAX, FIELDS_ROWS_MAX)));
    fields_open(&f, FIELDS_COLS_MAX - 1, FIELDS_ROWS_MAX - 1, &r);
    CHECK(mines_laid(&f) == FIELDS_CELLS_MAX - 9 && f.state != FIELDS_LOST);
}

static void test_fields_that_cannot_be(void) {
    struct fields f;
    CHECK(fields_new(&f, 10, 8, 10));
    CHECK(!fields_new(&f, 0, 8, 1) && !fields_new(&f, 10, 0, 1) && !fields_new(&f, -3, 8, 1));
    CHECK(!fields_new(&f, FIELDS_COLS_MAX + 1, 8, 1) && !fields_new(&f, 10, FIELDS_ROWS_MAX + 1, 1));
    CHECK(!fields_new(&f, 10, 8, 0) && !fields_new(&f, 10, 8, -1) && !fields_new(&f, 10, 8, 80));
    CHECK(!fields_new(&f, 3, 3, 1) && !fields_new(&f, 1, 1, 1)); /* no cell away from a first opening */
    CHECK(f.cols == 10 && f.rows == 8 && f.mines == 10); /* a refusal leaves the field as it was */
    CHECK(fields_most_mines(3, 3) == 0 && fields_most_mines(4, 1) == 1 && fields_most_mines(0, 5) == 0 && fields_most_mines(-2, -2) == 0);
    CHECK(fields_new(&f, 4, 1, 1));
}

static void test_the_three_sizes(void) {
    struct fields f;
    for (uint32_t i = 0; i < FIELDS_SIZES; i++) {
        const struct fields_size *size = fields_size(i);
        CHECK(fields_new(&f, size->cols, size->rows, size->mines));
        CHECK(size->name[0] != '\0' && size->key[0] != '\0');
    }
    CHECK(fields_size(FIELDS_SIZES) == fields_size(0) && fields_size(0xffffffffu) == fields_size(0));
}

/* ── the best times ───────────────────────────────────────────────────── */

static void parse(const char *text, uint32_t best[FIELDS_SIZES]) {
    fields_times_parse(text, strlen(text), best);
}

static void test_times_there_and_back(void) {
    uint32_t best[FIELDS_SIZES] = {42, 0, 99999}, read[FIELDS_SIZES] = {7, 7, 7};
    char text[FIELDS_TIMES_TEXT];
    size_t n = fields_times_format(best, text);
    CHECK(n == strlen(text) && strcmp(text, "paddock 42\noutback 99999\n") == 0);
    fields_times_parse(text, n, read);
    CHECK(read[0] == 42 && read[1] == 0 && read[2] == 99999);
    best[1] = 4000000000u; /* a time beyond the longest is written as the longest */
    n = fields_times_format(best, text);
    CHECK(n < FIELDS_TIMES_TEXT && strstr(text, "meadow 99999\n") != NULL);
    memset(best, 0, sizeof best);
    CHECK(fields_times_format(best, text) == 0 && text[0] == '\0');
}

static void test_times_from_an_empty_or_strange_file(void) {
    uint32_t best[FIELDS_SIZES] = {1, 2, 3};
    fields_times_parse("", 0, best);
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    fields_times_parse(NULL, 0, best);
    CHECK(best[0] == 0);
    parse("\n\n\n", best);
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    parse("\x7f" "ELF\x01\x02 garbage \xff\xfe\n%s%s%n\npaddock\npaddock \n paddock 5\nPaddock 5\npaddockk 5\n", best);
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    parse("meadow 61", best); /* no end of line after the last one */
    CHECK(best[1] == 61);
    parse("first line\nmeadow 61\nlast line\noutback 9\n", best);
    CHECK(best[0] == 0 && best[1] == 61 && best[2] == 9);
    parse("meadow 61\nmeadow 30\n", best); /* said twice: the later one */
    CHECK(best[1] == 30);
}

static void test_times_that_are_no_times(void) {
    uint32_t best[FIELDS_SIZES];
    parse("paddock 0\nmeadow -5\noutback +5\n", best);
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    parse("paddock 100000\nmeadow 99999999999999999999999999\noutback 18446744073709551617\n", best); /* too long, and huge */
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    parse("paddock 12abc\nmeadow 1 2\noutback 0x10\n", best);
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    parse("paddock 12\r\nmeadow\t12\noutback  12\n", best); /* another end of line, a tab, two spaces */
    CHECK(best[0] == 0 && best[1] == 0 && best[2] == 0);
    parse("paddock 00042\nmeadow 99999\noutback 1\n", best);
    CHECK(best[0] == 42 && best[1] == 99999 && best[2] == 1);
}

static void test_times_from_overlong_lines_and_bytes_of_nothing(void) {
    static char text[20000];
    static const char nothing[] = "pad\0dock 5\nmeadow 7\n\0\0\0outback 8\n";
    uint32_t best[FIELDS_SIZES];
    size_t n;
    memset(text, 'a', sizeof text);
    memcpy(text, "paddock 5", 9); /* a good beginning of a line that never ends */
    fields_times_parse(text, sizeof text, best);
    CHECK(best[0] == 0);
    n = sizeof text - 11u;
    memcpy(text + n, "\nmeadow 77\n", 11); /* the line after it is read as it stands */
    fields_times_parse(text, sizeof text, best);
    CHECK(best[0] == 0 && best[1] == 77);
    memset(text, '9', sizeof text);
    memcpy(text, "outback ", 8); /* twenty thousand digits */
    fields_times_parse(text, sizeof text, best);
    CHECK(best[2] == 0);
    fields_times_parse(nothing, sizeof nothing - 1u, best);
    CHECK(best[0] == 0 && best[1] == 7 && best[2] == 0);
    fields_times_parse("meadow 77\n", 8, best); /* only the bytes given are read: "meadow 7" */
    CHECK(best[1] == 7);
}

static void test_a_better_time(void) {
    CHECK(fields_times_better(0, 50) && fields_times_better(60, 59));
    CHECK(!fields_times_better(60, 60) && !fields_times_better(60, 61));
    CHECK(fields_times_better(0, 0) && fields_times_better(2, 0) && !fields_times_better(1, 0)); /* no time at all is a second */
    CHECK(!fields_times_better(0, FIELDS_TIME_MOST + 1u) && fields_times_better(0, FIELDS_TIME_MOST));
}

static void test_the_clock(void) {
    char clock[FIELDS_CLOCK];
    fields_clock(0, clock);
    CHECK(strcmp(clock, "0:00") == 0);
    fields_clock(59, clock);
    CHECK(strcmp(clock, "0:59") == 0);
    fields_clock(754, clock);
    CHECK(strcmp(clock, "12:34") == 0);
    fields_clock(0xffffffffu, clock);
    CHECK(strcmp(clock, "1666:39") == 0); /* cut at the longest */
}

int main(void) {
    RUN(test_no_mine_under_or_around_the_first_opening);
    RUN(test_the_mines_differ_from_game_to_game);
    RUN(test_the_cells_around_corners_and_edges);
    RUN(test_the_numbers_on_corners_and_edges);
    RUN(test_an_empty_cell_opens_its_area);
    RUN(test_an_area_goes_around_a_flag);
    RUN(test_the_last_safe_cell_wins);
    RUN(test_a_mine_loses);
    RUN(test_flags);
    RUN(test_presses_outside_the_field_do_nothing);
    RUN(test_a_number_with_its_flags_opens_the_rest);
    RUN(test_a_number_with_a_wrong_flag_loses);
    RUN(test_the_fullest_field);
    RUN(test_fields_that_cannot_be);
    RUN(test_the_three_sizes);
    RUN(test_times_there_and_back);
    RUN(test_times_from_an_empty_or_strange_file);
    RUN(test_times_that_are_no_times);
    RUN(test_times_from_overlong_lines_and_bytes_of_nothing);
    RUN(test_a_better_time);
    RUN(test_the_clock);
    return check_failures == 0 ? 0 : 1;
}
