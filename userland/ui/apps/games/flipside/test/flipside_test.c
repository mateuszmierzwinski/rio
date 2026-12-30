/* flipside: the opening's moves, discs turned in all eight directions, a
 * pass, a game over with squares still empty, and the computer player:
 * always a legal move, never more positions than its limit. */
#include "flipside.h"

#include <string.h>

#include "check.h"

#define SQ(row, col) ((row) * FLIPSIDE_SIDE + (col))

static void empty_board(struct flipside *g, uint8_t turn) {
    memset(g, 0, sizeof *g);
    g->turn = turn;
}

static void test_the_opening_has_four_moves(void) {
    struct flipside g;
    uint8_t moves[FLIPSIDE_SQUARES];
    flipside_new(&g);
    CHECK(g.turn == FLIPSIDE_DARK && !g.over && g.passed == FLIPSIDE_EMPTY);
    CHECK(flipside_count(&g, FLIPSIDE_DARK) == 2 && flipside_count(&g, FLIPSIDE_LIGHT) == 2);
    CHECK(flipside_moves(&g, FLIPSIDE_DARK, moves) == 4);
    CHECK(moves[0] == SQ(2, 3) && moves[1] == SQ(3, 2) && moves[2] == SQ(4, 5) && moves[3] == SQ(5, 4));
    CHECK(flipside_moves(&g, FLIPSIDE_LIGHT, moves) == 4);
    CHECK(moves[0] == SQ(2, 4) && moves[1] == SQ(3, 5) && moves[2] == SQ(4, 2) && moves[3] == SQ(5, 3));
}

static void test_a_move_turns_what_it_closes_in(void) {
    struct flipside g;
    flipside_new(&g);
    CHECK(flipside_flips(&g, FLIPSIDE_DARK, SQ(2, 3)) == 1);
    CHECK(flipside_play(&g, SQ(2, 3)));
    CHECK(g.cell[SQ(2, 3)] == FLIPSIDE_DARK && g.cell[SQ(3, 3)] == FLIPSIDE_DARK && g.cell[SQ(4, 4)] == FLIPSIDE_LIGHT);
    CHECK(flipside_count(&g, FLIPSIDE_DARK) == 4 && flipside_count(&g, FLIPSIDE_LIGHT) == 1);
    CHECK(g.turn == FLIPSIDE_LIGHT && g.passed == FLIPSIDE_EMPTY && !g.over);
}

static void test_moves_that_are_not_legal(void) {
    struct flipside g, before;
    flipside_new(&g);
    before = g;
    CHECK(!flipside_play(&g, SQ(3, 3))); /* taken */
    CHECK(!flipside_play(&g, SQ(0, 0))); /* closes nothing in */
    CHECK(!flipside_play(&g, SQ(2, 4))); /* the other side's move, not this one's */
    CHECK(!flipside_play(&g, -1) && !flipside_play(&g, FLIPSIDE_SQUARES) && !flipside_play(&g, 1 << 20));
    CHECK(memcmp(&g, &before, sizeof g) == 0);
    CHECK(flipside_flips(&g, FLIPSIDE_DARK, -7) == 0 && flipside_flips(&g, FLIPSIDE_DARK, 64) == 0);
}

/* Light all around an empty square, Dark behind each: one disc turns them in all eight directions. */
static void test_discs_turn_in_all_eight_directions(void) {
    struct flipside g;
    empty_board(&g, FLIPSIDE_DARK);
    for (int32_t dr = -1; dr <= 1; dr++) {
        for (int32_t dc = -1; dc <= 1; dc++) {
            if (dr != 0 || dc != 0) {
                g.cell[SQ(3 + dr, 3 + dc)] = FLIPSIDE_LIGHT;
                g.cell[SQ(3 + 2 * dr, 3 + 2 * dc)] = FLIPSIDE_DARK;
            }
        }
    }
    CHECK(flipside_flips(&g, FLIPSIDE_DARK, SQ(3, 3)) == 8);
    CHECK(flipside_play(&g, SQ(3, 3)));
    CHECK(flipside_count(&g, FLIPSIDE_DARK) == 17 && flipside_count(&g, FLIPSIDE_LIGHT) == 0);
    CHECK(g.over); /* nothing of Light is left: nobody can move */
}

static void test_a_long_line_turns_and_an_open_one_does_not(void) {
    struct flipside g;
    empty_board(&g, FLIPSIDE_DARK);
    for (int32_t col = 1; col <= 6; col++) {
        g.cell[SQ(0, col)] = FLIPSIDE_LIGHT; /* six in a row, closed by Dark at the far end */
        g.cell[SQ(2, col)] = FLIPSIDE_LIGHT; /* six in a row that run to an empty square */
    }
    g.cell[SQ(0, 7)] = FLIPSIDE_DARK;
    for (int32_t col = 1; col <= 7; col++) {
        g.cell[SQ(4, col)] = FLIPSIDE_LIGHT; /* seven that run off the board's edge */
    }
    CHECK(flipside_flips(&g, FLIPSIDE_DARK, SQ(0, 0)) == 6);
    CHECK(flipside_flips(&g, FLIPSIDE_DARK, SQ(2, 0)) == 0 && flipside_flips(&g, FLIPSIDE_DARK, SQ(4, 0)) == 0);
    CHECK(flipside_play(&g, SQ(0, 0)));
    for (int32_t col = 0; col <= 7; col++) {
        CHECK(g.cell[SQ(0, col)] == FLIPSIDE_DARK);
    }
    CHECK(g.cell[SQ(2, 3)] == FLIPSIDE_LIGHT && g.cell[SQ(4, 3)] == FLIPSIDE_LIGHT);
}

/* After Dark's move Light has a disc but nothing to close in, and Dark has: Light passes. */
static void test_a_side_without_a_move_passes(void) {
    struct flipside g;
    uint8_t moves[FLIPSIDE_SQUARES];
    empty_board(&g, FLIPSIDE_DARK);
    g.cell[SQ(0, 1)] = FLIPSIDE_LIGHT, g.cell[SQ(0, 2)] = FLIPSIDE_DARK;
    g.cell[SQ(7, 1)] = FLIPSIDE_LIGHT;
    for (int32_t col = 2; col <= 7; col++) {
        g.cell[SQ(7, col)] = FLIPSIDE_DARK;
    }
    CHECK(flipside_play(&g, SQ(0, 0)));
    CHECK(flipside_moves(&g, FLIPSIDE_LIGHT, moves) == 0);
    CHECK(!g.over && g.turn == FLIPSIDE_DARK && g.passed == FLIPSIDE_LIGHT);
    CHECK(flipside_play(&g, SQ(7, 0))); /* Dark again, and that is the end */
    CHECK(g.over && g.passed == FLIPSIDE_EMPTY);
}

static void test_a_game_ends_with_squares_empty(void) {
    struct flipside g;
    empty_board(&g, FLIPSIDE_DARK);
    g.cell[SQ(0, 1)] = FLIPSIDE_LIGHT, g.cell[SQ(0, 2)] = FLIPSIDE_DARK;
    CHECK(flipside_play(&g, SQ(0, 0)));
    CHECK(g.over && flipside_count(&g, FLIPSIDE_DARK) == 3 && flipside_count(&g, FLIPSIDE_LIGHT) == 0);
    CHECK(flipside_count(&g, FLIPSIDE_EMPTY) == 61);
    CHECK(!flipside_play(&g, SQ(5, 5)) && !flipside_play(&g, SQ(0, 3))); /* nothing more is played */
    CHECK(flipside_choose(&g, FLIPSIDE_SHREWD, 1000u, &(struct gamekit_random){1}).square == -1);
}

/* One game played out by the easygoing player against itself; at every
 * position the three strengths are asked, and each must answer with a legal
 * move and within the limit. How many positions were asked. */
static uint32_t ask_through_a_game(uint64_t seed, uint32_t node_limit) {
    struct gamekit_random r;
    struct flipside g;
    uint32_t asked = 0;
    gamekit_random_seed(&r, seed);
    flipside_new(&g);
    while (!g.over) {
        struct flipside_choice shrewd = flipside_choose(&g, FLIPSIDE_SHREWD, node_limit, &r);
        struct flipside_choice keen = flipside_choose(&g, FLIPSIDE_KEEN, node_limit, &r);
        struct flipside_choice easy = flipside_choose(&g, FLIPSIDE_EASYGOING, node_limit, &r);
        CHECK(flipside_flips(&g, g.turn, shrewd.square) != 0 && shrewd.nodes <= node_limit);
        CHECK(shrewd.depth >= 0 && shrewd.depth <= FLIPSIDE_DEEPEST);
        CHECK(flipside_flips(&g, g.turn, keen.square) != 0 && keen.nodes == 0);
        CHECK(flipside_flips(&g, g.turn, easy.square) != 0);
        CHECK(flipside_play(&g, easy.square));
        asked++;
    }
    return asked;
}

static void test_the_computer_never_moves_illegally(void) {
    uint32_t asked = 0;
    for (uint64_t seed = 1; seed <= 8; seed++) {
        asked += ask_through_a_game(seed, 600u);
    }
    asked += ask_through_a_game(99, 0u); /* no position to look at: still a legal move */
    asked += ask_through_a_game(100, 1u);
    asked += ask_through_a_game(101, 7u);
    CHECK(asked >= 300u);
}

static void test_the_computer_keeps_to_the_game_s_limit(void) {
    struct gamekit_random r;
    struct flipside g;
    gamekit_random_seed(&r, 5);
    flipside_new(&g);
    for (int ply = 0; ply < 12 && !g.over; ply++) { /* into the middle game, where there is the most to look at */
        struct flipside_choice c = flipside_choose(&g, FLIPSIDE_SHREWD, FLIPSIDE_NODE_LIMIT, &r);
        CHECK(c.nodes <= FLIPSIDE_NODE_LIMIT && c.depth >= 1);
        CHECK(flipside_play(&g, c.square));
    }
}

static void test_the_keen_one_takes_the_most(void) {
    struct flipside g;
    struct gamekit_random r = {3};
    empty_board(&g, FLIPSIDE_DARK);
    g.cell[SQ(0, 1)] = FLIPSIDE_LIGHT, g.cell[SQ(0, 2)] = FLIPSIDE_DARK; /* one disc to turn here */
    for (int32_t col = 1; col <= 5; col++) {
        g.cell[SQ(5, col)] = FLIPSIDE_LIGHT; /* five there */
    }
    g.cell[SQ(5, 6)] = FLIPSIDE_DARK;
    for (int i = 0; i < 20; i++) {
        CHECK(flipside_choose(&g, FLIPSIDE_KEEN, 0, &r).square == SQ(5, 0));
    }
}

/* The side that looks ahead wins a game against the one that moves at random: 1 when Light (shrewd) won. */
static uint32_t shrewd_beats_easygoing(uint64_t seed) {
    struct gamekit_random r;
    struct flipside g;
    gamekit_random_seed(&r, seed);
    flipside_new(&g);
    while (!g.over) {
        enum flipside_strength mover = g.turn == FLIPSIDE_LIGHT ? FLIPSIDE_SHREWD : FLIPSIDE_EASYGOING;
        CHECK(flipside_play(&g, flipside_choose(&g, mover, 1500u, &r).square));
    }
    return flipside_count(&g, FLIPSIDE_LIGHT) > flipside_count(&g, FLIPSIDE_DARK) ? 1u : 0u;
}

static void test_looking_ahead_wins_more(void) {
    uint32_t won = 0;
    for (uint64_t seed = 1; seed <= 12; seed++) {
        won += shrewd_beats_easygoing(seed);
    }
    CHECK(won >= 10u);
}

int main(void) {
    RUN(test_the_opening_has_four_moves);
    RUN(test_a_move_turns_what_it_closes_in);
    RUN(test_moves_that_are_not_legal);
    RUN(test_discs_turn_in_all_eight_directions);
    RUN(test_a_long_line_turns_and_an_open_one_does_not);
    RUN(test_a_side_without_a_move_passes);
    RUN(test_a_game_ends_with_squares_empty);
    RUN(test_the_computer_never_moves_illegally);
    RUN(test_the_computer_keeps_to_the_game_s_limit);
    RUN(test_the_keen_one_takes_the_most);
    RUN(test_looking_ahead_wins_more);
    return check_failures == 0 ? 0 : 1;
}
