/* kulki: the way a ball may go, lines in the four directions, balls falling, the end, the score, one step back, a seed's game. */
#include "kulki.h"

#include <string.h>

#include "check.h"

#define AT(x, y) ((uint32_t)(y) * KULKI_SIDE + (uint32_t)(x))

/* A board from nine rows of nine characters: '.' empty, '1'..'7' a ball. */
static struct kulki_board board_of(const char *const rows[KULKI_SIDE]) {
    struct kulki_board b;
    memset(&b, 0, sizeof b);
    for (uint32_t i = 0; i < KULKI_CELLS; i++) {
        char c = rows[i / KULKI_SIDE][i % KULKI_SIDE];
        b.cell[i] = c == '.' ? KULKI_EMPTY : (uint8_t)(c - '0');
    }
    b.coming[0] = 1, b.coming[1] = 2, b.coming[2] = 3;
    dice_seed(&b.dice, 1);
    return b;
}

/* A full board on which no two balls of a colour touch, so that no line can ever come off. */
static struct kulki_board full_board(void) {
    struct kulki_board b;
    memset(&b, 0, sizeof b);
    for (uint32_t i = 0; i < KULKI_CELLS; i++) {
        b.cell[i] = (uint8_t)(1u + (i % KULKI_SIDE + 2u * (i / KULKI_SIDE)) % KULKI_COLOURS);
    }
    b.coming[0] = 1, b.coming[1] = 2, b.coming[2] = 3;
    dice_seed(&b.dice, 1);
    return b;
}

static uint32_t balls_on(const struct kulki_board *b) {
    return KULKI_CELLS - kulki_empty_cells(b);
}

static bool same_board(const struct kulki_board *a, const struct kulki_board *b) {
    return memcmp(a->cell, b->cell, sizeof a->cell) == 0 && memcmp(a->coming, b->coming, sizeof a->coming) == 0 &&
           a->score == b->score && a->dice.state == b->dice.state && a->over == b->over;
}

static bool beside(uint32_t a, uint32_t b) {
    int32_t dx = (int32_t)(a % KULKI_SIDE) - (int32_t)(b % KULKI_SIDE), dy = (int32_t)(a / KULKI_SIDE) - (int32_t)(b / KULKI_SIDE);
    return dx * dx + dy * dy == 1;
}

/* ── the way ───────────────────────────────────────────────────────────── */

static const char *const walled[KULKI_SIDE] = {
    "1.2......",
    "..2......",
    "..2......",
    "..2......",
    "222...333",
    "......3.3",
    "......3.4",
    "......333",
    ".........",
};

static void test_a_way_straight_and_round_a_wall(void) {
    struct kulki_board b = board_of(walled);
    uint8_t way[KULKI_CELLS];
    CHECK(kulki_way(&b, AT(0, 0), AT(1, 0), way) == 2 && way[0] == AT(0, 0) && way[1] == AT(1, 0));
    CHECK(kulki_way(&b, AT(0, 0), AT(1, 3), way) == 5); /* inside its room: one across, three down */
    b.cell[AT(1, 4)] = KULKI_EMPTY; /* a door in the wall */
    uint32_t cells = kulki_way(&b, AT(0, 0), AT(3, 0), way); /* three across as the crow flies, but round the wall */
    CHECK(cells == 14); /* down its room, through the door, along under the wall, and up */
    CHECK(way[0] == AT(0, 0) && way[cells - 1u] == AT(3, 0));
    for (uint32_t i = 1; i < cells; i++) {
        CHECK(beside(way[i - 1u], way[i]));
        CHECK(b.cell[way[i]] == KULKI_EMPTY);
    }
}

static void test_no_way_when_shut_in(void) {
    struct kulki_board b = board_of(walled);
    uint8_t way[KULKI_CELLS] = {0xee};
    CHECK(kulki_way(&b, AT(0, 0), AT(3, 0), way) == 0); /* the wall is whole */
    CHECK(kulki_way(&b, AT(8, 6), AT(7, 5), way) == 3); /* the 4 in the ring's side reaches the two cells inside */
    CHECK(kulki_way(&b, AT(8, 6), AT(0, 8), way) == 0); /* and nothing outside */
    CHECK(kulki_way(&b, AT(2, 0), AT(7, 5), way) == 0); /* nor does a ball outside come in */
    way[0] = 0xee;
    CHECK(kulki_way(&b, AT(0, 0), AT(8, 8), way) == 0 && way[0] == 0xee); /* a failure writes nothing */
    CHECK(kulki_way(&b, AT(2, 0), AT(8, 8), way) != 0 && way[0] == AT(2, 0));
}

static void test_no_way_to_what_is_no_target(void) {
    struct kulki_board b = board_of(walled);
    uint8_t way[KULKI_CELLS];
    CHECK(kulki_way(&b, AT(0, 0), AT(0, 0), way) == 0);   /* the ball's own cell */
    CHECK(kulki_way(&b, AT(0, 0), AT(2, 0), way) == 0);   /* another ball */
    CHECK(kulki_way(&b, AT(1, 0), AT(1, 1), way) == 0);   /* no ball to move */
    CHECK(kulki_way(&b, KULKI_CELLS, AT(1, 1), way) == 0); /* no such cell */
    CHECK(kulki_way(&b, AT(0, 0), KULKI_CELLS, way) == 0);
    CHECK(kulki_way(&b, AT(0, 0), 0xffffffffu, way) == 0);
}

/* ── lines ─────────────────────────────────────────────────────────────── */

static const char *const lines[KULKI_SIDE] = {
    "11111...2",
    "3......2.",
    "3.4...2..",
    "3..4.2...",
    "3...2....",
    "3....4...",
    "......4..",
    "5555.....",
    "666666666",
};

static void test_a_line_in_each_direction(void) {
    struct kulki_board b = board_of(lines);
    CHECK(kulki_take_lines(&b, AT(2, 0)) == 5 && b.cell[AT(0, 0)] == KULKI_EMPTY && b.cell[AT(4, 0)] == KULKI_EMPTY); /* across */
    CHECK(kulki_take_lines(&b, AT(0, 5)) == 5 && b.cell[AT(0, 1)] == KULKI_EMPTY);                                   /* down, from its end */
    CHECK(kulki_take_lines(&b, AT(4, 4)) == 5 && b.cell[AT(8, 0)] == KULKI_EMPTY);                                   /* up to the right */
    b.cell[AT(4, 4)] = 4;
    CHECK(kulki_take_lines(&b, AT(2, 2)) == 5 && b.cell[AT(6, 6)] == KULKI_EMPTY);                                   /* down to the right */
    CHECK(balls_on(&b) == 4u + 9u);
}

static void test_lines_longer_than_five(void) {
    struct kulki_board b = board_of(lines);
    CHECK(kulki_take_lines(&b, AT(8, 8)) == 9); /* the whole row, from its last cell */
    b.cell[AT(4, 7)] = 5, b.cell[AT(5, 7)] = 5;
    CHECK(kulki_take_lines(&b, AT(3, 7)) == 6);
    CHECK(kulki_points(5) == 10 && kulki_points(6) == 18 && kulki_points(7) == 28 && kulki_points(9) == 54);
    CHECK(kulki_points(6) > kulki_points(5) + 2u); /* a longer line is worth more a ball */
}

static void test_what_is_no_line(void) {
    struct kulki_board b = board_of(lines);
    CHECK(kulki_take_lines(&b, AT(1, 7)) == 0 && balls_on(&b) == 32); /* four */
    CHECK(kulki_take_lines(&b, AT(4, 2)) == 0);                       /* an empty cell */
    CHECK(kulki_take_lines(&b, KULKI_CELLS) == 0);                    /* no cell */
    b.cell[AT(2, 0)] = 7;
    CHECK(kulki_take_lines(&b, AT(0, 0)) == 0 && kulki_take_lines(&b, AT(2, 0)) == 0); /* five cells, but not one colour */
    CHECK(kulki_points(0) == 0 && kulki_points(4) == 0);
    b = board_of(lines);
    b.cell[AT(8, 6)] = 5; /* the cell before row 7's 5555: a line does not go on round the board's edge */
    CHECK(kulki_take_lines(&b, AT(0, 7)) == 0);
}

static const char *const crossing[KULKI_SIDE] = {
    "7........",
    ".7.......",
    "77.77...2",
    "...7.....",
    "....7....",
    ".........",
    ".........",
    ".........",
    "7........",
};

static void test_two_lines_crossing_through_the_moved_ball(void) {
    struct kulki k;
    kulki_new(&k, 3);
    k.now = board_of(crossing);
    CHECK(kulki_move(&k, AT(0, 8), AT(2, 2)) == KULKI_SCORED);
    CHECK(balls_on(&k.now) == 1);              /* nine came off: the ball where they cross once */
    CHECK(k.now.cell[AT(8, 2)] == 2);
    CHECK(k.now.score == kulki_points(9));
    CHECK(k.now.coming[0] == 1 && k.now.coming[1] == 2 && k.now.coming[2] == 3); /* and nothing fell */
}

/* ── balls falling, and the end ────────────────────────────────────────── */

static void test_three_fall_after_a_move_that_takes_nothing(void) {
    struct kulki k;
    kulki_new(&k, 3);
    k.now = board_of(crossing);
    CHECK(kulki_move(&k, AT(8, 2), AT(8, 3)) == KULKI_MOVED);
    CHECK(balls_on(&k.now) == 10u + 3u && k.now.score == 0 && !k.now.over);
    for (uint32_t i = 0; i < KULKI_COMING; i++) {
        CHECK(k.now.coming[i] >= 1 && k.now.coming[i] <= KULKI_COLOURS);
    }
}

static void test_fewer_than_three_cells_free(void) {
    struct kulki_board b = full_board();
    b.cell[AT(0, 0)] = b.cell[AT(5, 5)] = KULKI_EMPTY;
    kulki_drop(&b);
    CHECK(kulki_empty_cells(&b) == 0 && b.over); /* two fell, the third had nowhere to go */
    CHECK(b.cell[AT(0, 0)] != KULKI_EMPTY && b.cell[AT(5, 5)] != KULKI_EMPTY);
    b = full_board();
    b.cell[AT(4, 4)] = KULKI_EMPTY;
    kulki_drop(&b);
    CHECK(b.over && b.cell[AT(4, 4)] == 1); /* the first announced */
    b = full_board();
    kulki_drop(&b);
    CHECK(b.over && kulki_empty_cells(&b) == 0); /* none free: nothing falls */
    b = full_board();
    b.cell[AT(0, 0)] = b.cell[AT(5, 5)] = b.cell[AT(8, 8)] = b.cell[AT(3, 1)] = KULKI_EMPTY;
    kulki_drop(&b);
    CHECK(!b.over && kulki_empty_cells(&b) == 1); /* four free: three fall and the game goes on */
}

static void test_a_falling_ball_that_completes_a_line(void) {
    struct kulki_board b = full_board();
    for (uint32_t x = 0; x < 4u; x++) {
        b.cell[AT(x, 0)] = 1; /* 1111 and one free cell: the first announced is a 1 */
    }
    b.cell[AT(4, 0)] = KULKI_EMPTY;
    b.cell[AT(0, 1)] = 5, b.cell[AT(1, 1)] = 6; /* keep the 1s of row 1 from joining */
    kulki_drop(&b);
    CHECK(b.score == kulki_points(5));
    CHECK(!b.over && kulki_empty_cells(&b) == 3); /* five off, then the other two fell */
}

static void test_the_game_ends_on_a_full_board(void) {
    struct kulki k;
    kulki_new(&k, 9);
    k.now = full_board();
    k.now.cell[AT(0, 0)] = k.now.cell[AT(1, 0)] = KULKI_EMPTY;
    CHECK(!k.now.over);
    CHECK(kulki_move(&k, AT(2, 0), AT(0, 0)) == KULKI_MOVED); /* two free after it too, and two fall */
    CHECK(k.now.over);
    struct kulki_board ended = k.now;
    CHECK(kulki_move(&k, AT(3, 3), AT(0, 0)) == KULKI_ENDED);
    CHECK(same_board(&ended, &k.now));
    CHECK(kulki_undo(&k) && !k.now.over); /* the move that ended it can still be taken back */
}

/* ── moves, the score, one step back ───────────────────────────────────── */

static void test_moves_that_are_refused_change_nothing(void) {
    struct kulki k;
    kulki_new(&k, 3);
    k.now = board_of(walled);
    struct kulki_board was = k.now;
    CHECK(kulki_move(&k, AT(1, 0), AT(1, 1)) == KULKI_NO_BALL);
    CHECK(kulki_move(&k, KULKI_CELLS, AT(1, 1)) == KULKI_NO_BALL);
    CHECK(kulki_move(&k, AT(0, 0), AT(0, 0)) == KULKI_TAKEN);
    CHECK(kulki_move(&k, AT(0, 0), AT(2, 0)) == KULKI_TAKEN);
    CHECK(kulki_move(&k, AT(0, 0), KULKI_CELLS) == KULKI_TAKEN);
    CHECK(kulki_move(&k, AT(0, 0), AT(3, 0)) == KULKI_NO_WAY);
    CHECK(same_board(&was, &k.now) && !k.can_undo);
}

static void test_a_line_scores_and_nothing_falls(void) {
    struct kulki k;
    kulki_new(&k, 3);
    k.now = board_of(lines);
    k.now.cell[AT(8, 1)] = 5;
    uint32_t before = balls_on(&k.now);
    CHECK(kulki_move(&k, AT(8, 1), AT(4, 7)) == KULKI_SCORED);
    CHECK(k.now.score == 10 && balls_on(&k.now) == before - 5u);
    k.now.cell[AT(8, 1)] = 6; /* a second line adds to the score */
    k.now.cell[AT(8, 8)] = KULKI_EMPTY;
    CHECK(kulki_move(&k, AT(8, 1), AT(8, 8)) == KULKI_SCORED && k.now.score == 10u + 54u);
}

static void test_one_step_back(void) {
    struct kulki k;
    kulki_new(&k, 21);
    CHECK(!kulki_undo(&k)); /* a new game has nothing to take back */
    k.now = board_of(crossing);
    struct kulki_board was = k.now;
    CHECK(kulki_move(&k, AT(8, 2), AT(8, 3)) == KULKI_MOVED);
    struct kulki_board after = k.now;
    CHECK(!same_board(&was, &after));
    CHECK(kulki_undo(&k) && same_board(&was, &k.now));
    CHECK(!kulki_undo(&k)); /* one step only */
    CHECK(kulki_move(&k, AT(8, 2), AT(8, 3)) == KULKI_MOVED && same_board(&after, &k.now)); /* the same balls fall again */
    CHECK(kulki_move(&k, AT(0, 8), AT(2, 2)) == KULKI_SCORED);
    CHECK(kulki_undo(&k) && same_board(&after, &k.now)); /* a score is taken back with its line */
}

/* ── a seed's game ─────────────────────────────────────────────────────── */

static void test_a_new_game(void) {
    struct kulki k;
    kulki_new(&k, 1);
    CHECK(balls_on(&k.now) == KULKI_OPENING && k.now.score == 0 && !k.now.over && !k.can_undo);
    for (uint32_t i = 0; i < KULKI_CELLS; i++) {
        CHECK(k.now.cell[i] <= KULKI_COLOURS);
    }
    for (uint32_t i = 0; i < KULKI_COMING; i++) {
        CHECK(k.now.coming[i] >= 1 && k.now.coming[i] <= KULKI_COLOURS);
    }
}

/* The first move there is on the board: the first ball that can go anywhere, to the last cell it can reach. False when there is none. */
static bool play_any_move(struct kulki *k) {
    uint8_t way[KULKI_CELLS];
    for (uint32_t from = 0; from < KULKI_CELLS; from++) {
        for (uint32_t to = KULKI_CELLS; to-- > 0;) {
            if (kulki_way(&k->now, from, to, way) != 0) {
                enum kulki_moved moved = kulki_move(k, from, to);
                return moved == KULKI_MOVED || moved == KULKI_SCORED;
            }
        }
    }
    return false;
}

static void test_the_same_seed_gives_the_same_game(void) {
    struct kulki a, b, other;
    uint32_t moves = 0;
    kulki_new(&a, 1234), kulki_new(&b, 1234), kulki_new(&other, 1235);
    CHECK(same_board(&a.now, &b.now) && !same_board(&a.now, &other.now));
    while (!a.now.over && moves < 200u && play_any_move(&a)) {
        CHECK(play_any_move(&b));
        CHECK(same_board(&a.now, &b.now));
        moves++;
    }
    CHECK(moves >= 20u);                                       /* a board fills in about twenty-five moves that take nothing off */
    CHECK(a.now.over == (kulki_empty_cells(&a.now) == 0));
    CHECK(a.now.over || moves == 200u);
}

int main(void) {
    test_a_way_straight_and_round_a_wall();
    test_no_way_when_shut_in();
    test_no_way_to_what_is_no_target();
    test_a_line_in_each_direction();
    test_lines_longer_than_five();
    test_what_is_no_line();
    test_two_lines_crossing_through_the_moved_ball();
    test_three_fall_after_a_move_that_takes_nothing();
    test_fewer_than_three_cells_free();
    test_a_falling_ball_that_completes_a_line();
    test_the_game_ends_on_a_full_board();
    test_moves_that_are_refused_change_nothing();
    test_a_line_scores_and_nothing_falls();
    test_one_step_back();
    test_a_new_game();
    test_the_same_seed_gives_the_same_game();
    return failures;
}
