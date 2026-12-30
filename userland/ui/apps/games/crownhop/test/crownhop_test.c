/* crownhop: the opening, a jump that must be made, chains of jumps,
 * crowning (which ends the move), kings, losing by having no move, the two
 * draws, a person's presses, and the computer player: always a legal move,
 * never more positions than its limit. */
#include "crownhop.h"

#include <string.h>

#include "check.h"

#define SQ(row, col) ((row) * CROWNHOP_SIDE + (col))
#define AMBER_KING (CROWNHOP_AMBER | CROWNHOP_KING)
#define TEAL_KING (CROWNHOP_TEAL | CROWNHOP_KING)

/* A game on an empty board, for the test to stand pieces on; `begin` once they stand. */
static void empty_game(struct crownhop *g, uint8_t turn) {
    memset(g, 0, sizeof *g);
    g->board.turn = turn;
    g->outcome = CROWNHOP_PLAYING;
}

/* The game begun from the pieces stood on its board: that position counts as seen. */
static void begin(struct crownhop *g) {
    struct crownhop_board b = g->board;
    crownhop_begin_from(g, &b);
}

static uint32_t pieces(const struct crownhop_board *b, uint8_t side) {
    uint32_t n = 0;
    for (int32_t at = 0; at < CROWNHOP_SQUARES; at++) {
        n += crownhop_side_of(b->cell[at]) == side ? 1u : 0u;
    }
    return n;
}

/* The legal move from one square that ends on another, played; false when there is none. */
static bool play_from_to(struct crownhop *g, int32_t from, int32_t to) {
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    uint32_t n = crownhop_moves(&g->board, moves);
    for (uint32_t i = 0; i < n; i++) {
        if (moves[i].from == from && moves[i].to[moves[i].steps - 1u] == to) {
            return crownhop_play(g, &moves[i]);
        }
    }
    return false;
}

static void test_the_opening(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    crownhop_new(&g);
    CHECK(pieces(&g.board, CROWNHOP_AMBER) == 12 && pieces(&g.board, CROWNHOP_TEAL) == 12);
    CHECK(g.board.turn == CROWNHOP_AMBER && g.outcome == CROWNHOP_PLAYING);
    CHECK(g.board.cell[SQ(7, 0)] == CROWNHOP_AMBER && g.board.cell[SQ(0, 1)] == CROWNHOP_TEAL);
    CHECK(g.board.cell[SQ(7, 1)] == CROWNHOP_EMPTY && g.board.cell[SQ(3, 0)] == CROWNHOP_EMPTY && g.board.cell[SQ(4, 1)] == CROWNHOP_EMPTY);
    CHECK(crownhop_moves(&g.board, moves) == 7); /* the front row's four men: one, two, two and two ways */
    for (uint32_t i = 0; i < 7; i++) {
        CHECK(!moves[i].capture && moves[i].steps == 1 && moves[i].from / CROWNHOP_SIDE == 5 && moves[i].to[0] / CROWNHOP_SIDE == 4);
    }
}

static void test_a_man_steps_forward_only(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(4, 3)] = CROWNHOP_AMBER;
    g.board.cell[SQ(0, 1)] = CROWNHOP_TEAL;
    CHECK(crownhop_moves(&g.board, moves) == 2);
    CHECK(moves[0].to[0] == SQ(3, 2) && moves[1].to[0] == SQ(3, 4));
    g.board.turn = CROWNHOP_TEAL;
    CHECK(crownhop_moves(&g.board, moves) == 2 && moves[0].to[0] == SQ(1, 0) && moves[1].to[0] == SQ(1, 2)); /* Teal goes down */
}

static void test_a_jump_must_be_made(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(5, 2)] = CROWNHOP_AMBER, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL;
    g.board.cell[SQ(7, 6)] = CROWNHOP_AMBER; /* a man that could step, were there no jump */
    g.board.cell[SQ(0, 7)] = CROWNHOP_TEAL;
    CHECK(crownhop_moves(&g.board, moves) == 1);
    CHECK(moves[0].capture && moves[0].from == SQ(5, 2) && moves[0].steps == 1 && moves[0].to[0] == SQ(3, 4) && moves[0].over[0] == SQ(4, 3));
    CHECK(!crownhop_play(&g, &(struct crownhop_move){.from = SQ(7, 6), .steps = 1, .to = {SQ(6, 5)}})); /* the step is refused */
    CHECK(!crownhop_play(&g, &(struct crownhop_move){.from = SQ(5, 2), .steps = 1, .to = {SQ(4, 1)}}));
    CHECK(g.board.cell[SQ(7, 6)] == CROWNHOP_AMBER && g.board.turn == CROWNHOP_AMBER);
    CHECK(crownhop_play(&g, &moves[0]));
    CHECK(g.board.cell[SQ(4, 3)] == CROWNHOP_EMPTY && g.board.cell[SQ(3, 4)] == CROWNHOP_AMBER && g.board.cell[SQ(5, 2)] == CROWNHOP_EMPTY);
    CHECK(g.board.turn == CROWNHOP_TEAL && pieces(&g.board, CROWNHOP_TEAL) == 1);
}

static void test_what_cannot_be_jumped(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(3, 2)] = CROWNHOP_AMBER, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL; /* behind the man: men do not jump backward */
    g.board.cell[SQ(2, 1)] = CROWNHOP_TEAL, g.board.cell[SQ(1, 0)] = CROWNHOP_TEAL; /* the square behind it is taken */
    g.board.cell[SQ(2, 3)] = CROWNHOP_AMBER; /* its own side's piece */
    g.board.cell[SQ(5, 6)] = CROWNHOP_AMBER, g.board.cell[SQ(4, 7)] = CROWNHOP_TEAL; /* at the board's edge: nowhere to land */
    for (uint32_t i = 0, n = crownhop_moves(&g.board, moves); i < n; i++) {
        CHECK(!moves[i].capture);
    }
    CHECK(crownhop_moves(&g.board, moves) == 3); /* (2,3) two ways and (5,6) one way; (3,2) is shut in */
}

static void test_a_chain_of_jumps_goes_on(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(7, 0)] = CROWNHOP_AMBER;
    g.board.cell[SQ(6, 1)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL, g.board.cell[SQ(0, 7)] = CROWNHOP_TEAL;
    CHECK(crownhop_moves(&g.board, moves) == 1); /* the chain whole: stopping after the first jump is no move */
    CHECK(moves[0].capture && moves[0].steps == 2 && moves[0].to[0] == SQ(5, 2) && moves[0].to[1] == SQ(3, 4));
    CHECK(moves[0].over[0] == SQ(6, 1) && moves[0].over[1] == SQ(4, 3));
    CHECK(!crownhop_play(&g, &(struct crownhop_move){.from = SQ(7, 0), .steps = 1, .capture = true, .to = {SQ(5, 2)}, .over = {SQ(6, 1)}}));
    CHECK(crownhop_play(&g, &moves[0]));
    CHECK(pieces(&g.board, CROWNHOP_TEAL) == 1 && g.board.cell[SQ(3, 4)] == CROWNHOP_AMBER && g.board.cell[SQ(5, 2)] == CROWNHOP_EMPTY);
}

static void test_a_chain_may_branch(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(7, 0)] = CROWNHOP_AMBER;
    g.board.cell[SQ(6, 1)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 1)] = CROWNHOP_TEAL;
    g.board.cell[SQ(2, 5)] = CROWNHOP_TEAL; /* a third jump on one of the two paths */
    CHECK(crownhop_moves(&g.board, moves) == 2); /* the shorter path is as legal as the longer */
    CHECK(moves[0].steps == 2 && moves[0].to[1] == SQ(3, 0));
    CHECK(moves[1].steps == 3 && moves[1].to[1] == SQ(3, 4) && moves[1].to[2] == SQ(1, 6));
}

static void test_a_man_is_crowned_on_the_far_row(void) {
    struct crownhop g;
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(1, 2)] = CROWNHOP_AMBER, g.board.cell[SQ(6, 5)] = CROWNHOP_TEAL, g.board.cell[SQ(5, 0)] = CROWNHOP_TEAL;
    CHECK(play_from_to(&g, SQ(1, 2), SQ(0, 1)));
    CHECK(g.board.cell[SQ(0, 1)] == AMBER_KING);
    CHECK(play_from_to(&g, SQ(6, 5), SQ(7, 4))); /* and Teal's on the foot row */
    CHECK(g.board.cell[SQ(7, 4)] == TEAL_KING);
    CHECK(play_from_to(&g, SQ(0, 1), SQ(1, 2))); /* a king steps backward */
    CHECK(g.board.cell[SQ(1, 2)] == AMBER_KING);
}

/* The rule: a man crowned in the middle of a chain stops there, though as a king it could jump on. */
static void test_crowning_ends_the_move(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(2, 1)] = CROWNHOP_AMBER;
    g.board.cell[SQ(1, 2)] = CROWNHOP_TEAL; /* jumped onto the far row */
    g.board.cell[SQ(1, 4)] = CROWNHOP_TEAL; /* which a king on (0, 3) could jump next, down to (2, 5) */
    CHECK(crownhop_moves(&g.board, moves) == 1 && moves[0].capture && moves[0].steps == 1 && moves[0].to[0] == SQ(0, 3));
    CHECK(crownhop_play(&g, &moves[0]));
    CHECK(g.board.cell[SQ(0, 3)] == AMBER_KING && g.board.cell[SQ(1, 4)] == CROWNHOP_TEAL && g.board.turn == CROWNHOP_TEAL);
}

static void test_a_king_jumps_both_ways(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(3, 2)] = AMBER_KING;
    g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL; /* behind it */
    g.board.cell[SQ(6, 5)] = TEAL_KING;     /* then one back up to the right is not there: the chain is one jump */
    CHECK(crownhop_moves(&g.board, moves) == 1 && moves[0].capture && moves[0].to[0] == SQ(5, 4));
    g.board.cell[SQ(6, 5)] = CROWNHOP_EMPTY, g.board.cell[SQ(6, 3)] = CROWNHOP_TEAL, g.board.cell[SQ(6, 1)] = CROWNHOP_TEAL;
    CHECK(crownhop_moves(&g.board, moves) == 1); /* down, down again, and back up: a king turns in a chain */
    CHECK(moves[0].steps == 3 && moves[0].to[0] == SQ(5, 4) && moves[0].to[1] == SQ(7, 2) && moves[0].to[2] == SQ(5, 0));
    CHECK(crownhop_play(&g, &moves[0]) && pieces(&g.board, CROWNHOP_TEAL) == 0);
    CHECK(g.outcome == CROWNHOP_AMBER_WON);
}

static void test_a_side_with_no_piece_has_lost(void) {
    struct crownhop g;
    empty_game(&g, CROWNHOP_TEAL);
    g.board.cell[SQ(3, 2)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 3)] = CROWNHOP_AMBER;
    CHECK(play_from_to(&g, SQ(3, 2), SQ(5, 4)));
    CHECK(pieces(&g.board, CROWNHOP_AMBER) == 0 && g.outcome == CROWNHOP_TEAL_WON);
    CHECK(!play_from_to(&g, SQ(5, 4), SQ(6, 5))); /* nothing is played after the end */
}

static void test_a_side_shut_in_has_lost(void) {
    struct crownhop g;
    empty_game(&g, CROWNHOP_TEAL);
    g.board.cell[SQ(7, 0)] = CROWNHOP_AMBER;
    g.board.cell[SQ(6, 1)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL;
    CHECK(play_from_to(&g, SQ(4, 3), SQ(5, 2))); /* behind the man in front of Amber's: it can neither step nor jump */
    CHECK(pieces(&g.board, CROWNHOP_AMBER) == 1 && g.outcome == CROWNHOP_TEAL_WON);
    CHECK(!crownhop_choose(&g.board, CROWNHOP_SHREWD, 1000u, &(struct gamekit_random){1}).found);
}

static void test_the_same_position_a_third_time_is_a_draw(void) {
    struct crownhop g;
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(7, 0)] = AMBER_KING, g.board.cell[SQ(0, 7)] = TEAL_KING;
    begin(&g); /* the first time */
    for (int round = 1; round <= 2; round++) {
        CHECK(play_from_to(&g, SQ(7, 0), SQ(6, 1)) && g.outcome == CROWNHOP_PLAYING);
        CHECK(play_from_to(&g, SQ(0, 7), SQ(1, 6)) && g.outcome == CROWNHOP_PLAYING);
        CHECK(play_from_to(&g, SQ(6, 1), SQ(7, 0)) && g.outcome == CROWNHOP_PLAYING);
        CHECK(play_from_to(&g, SQ(1, 6), SQ(0, 7)));
        CHECK(g.outcome == (round < 2 ? CROWNHOP_PLAYING : CROWNHOP_DRAWN_REPEATED)); /* back where it began: the second time, then the third */
    }
    CHECK(!play_from_to(&g, SQ(7, 0), SQ(6, 1)));
}

static void test_the_same_squares_with_the_other_side_to_move_are_another_position(void) {
    struct crownhop a, b;
    empty_game(&a, CROWNHOP_AMBER), empty_game(&b, CROWNHOP_TEAL);
    a.board.cell[SQ(7, 0)] = b.board.cell[SQ(7, 0)] = AMBER_KING;
    a.board.cell[SQ(0, 7)] = b.board.cell[SQ(0, 7)] = TEAL_KING;
    begin(&a), begin(&b);
    CHECK(a.seen_count == 1 && b.seen_count == 1 && a.seen[0] != b.seen[0]);
}

/* Amber's king goes round a loop of six squares and Teal's round one of
 * eight, far from each other: the two together are where they were only
 * every twenty-four moves each, so no position comes a third time before
 * the count of quiet moves ends the game. */
static void test_eighty_quiet_moves_are_a_draw(void) {
    static const int32_t amber[6] = {SQ(7, 2), SQ(6, 1), SQ(5, 0), SQ(4, 1), SQ(5, 2), SQ(6, 3)};
    static const int32_t teal[8] = {SQ(0, 5), SQ(1, 6), SQ(2, 7), SQ(3, 6), SQ(4, 5), SQ(3, 4), SQ(2, 3), SQ(1, 4)};
    struct crownhop g;
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[amber[0]] = AMBER_KING, g.board.cell[teal[0]] = TEAL_KING;
    begin(&g);
    for (uint32_t move = 0; move < CROWNHOP_QUIET_LIMIT / 2u; move++) {
        CHECK(g.outcome == CROWNHOP_PLAYING && g.quiet == 2u * move);
        CHECK(play_from_to(&g, amber[move % 6u], amber[(move + 1u) % 6u]));
        CHECK(g.outcome == CROWNHOP_PLAYING);
        CHECK(play_from_to(&g, teal[move % 8u], teal[(move + 1u) % 8u]));
    }
    CHECK(g.quiet == CROWNHOP_QUIET_LIMIT && g.outcome == CROWNHOP_DRAWN_QUIET);
}

static void test_a_man_s_move_or_a_jump_starts_the_count_afresh(void) {
    struct crownhop g;
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(7, 0)] = AMBER_KING, g.board.cell[SQ(0, 7)] = TEAL_KING, g.board.cell[SQ(7, 6)] = CROWNHOP_AMBER;
    g.board.cell[SQ(0, 1)] = CROWNHOP_TEAL;
    begin(&g);
    CHECK(play_from_to(&g, SQ(7, 0), SQ(6, 1)) && play_from_to(&g, SQ(0, 7), SQ(1, 6)));
    CHECK(g.quiet == 2 && g.seen_count == 3);
    CHECK(play_from_to(&g, SQ(7, 6), SQ(6, 7))); /* a man moved: nothing before can come again */
    CHECK(g.quiet == 0 && g.seen_count == 1);
    CHECK(play_from_to(&g, SQ(1, 6), SQ(2, 5)) && play_from_to(&g, SQ(6, 1), SQ(5, 2)) && g.quiet == 2);
    CHECK(play_from_to(&g, SQ(0, 1), SQ(1, 0)) && g.quiet == 0);
    CHECK(play_from_to(&g, SQ(5, 2), SQ(4, 3)) && play_from_to(&g, SQ(2, 5), SQ(3, 6)) && g.quiet == 2);
    CHECK(play_from_to(&g, SQ(4, 3), SQ(3, 2)) && play_from_to(&g, SQ(3, 6), SQ(4, 5)) && g.quiet == 4);
    CHECK(play_from_to(&g, SQ(3, 2), SQ(2, 3)) && g.quiet == 5);
    CHECK(play_from_to(&g, SQ(4, 5), SQ(5, 6)) && g.quiet == 6 && g.seen_count == 7); /* Teal's king steps beside Amber's man... */
    CHECK(play_from_to(&g, SQ(6, 7), SQ(4, 5)) && g.quiet == 0 && g.seen_count == 1); /* ...and is jumped: a jump is not quiet */
}

/* ── a person's presses ───────────────────────────────────────────────── */

static void test_presses_make_a_step(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    struct crownhop_pick pick;
    uint32_t n, move = 99;
    crownhop_new(&g);
    n = crownhop_moves(&g.board, moves);
    crownhop_pick_clear(&pick);
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(4, 1), &move) == CROWNHOP_PICK_NOTHING); /* an empty square, nothing picked up */
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(6, 1), &move) == CROWNHOP_PICK_NOTHING); /* a man that cannot move */
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(2, 1), &move) == CROWNHOP_PICK_NOTHING); /* the other side's */
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(5, 2), &move) == CROWNHOP_PICK_CHANGED && pick.from == SQ(5, 2));
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(5, 4), &move) == CROWNHOP_PICK_CHANGED && pick.from == SQ(5, 4)); /* another piece instead */
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(3, 4), &move) == CROWNHOP_PICK_CHANGED && pick.from == -1); /* not where it can go: put down */
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(5, 4), &move) == CROWNHOP_PICK_CHANGED);
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(4, 3), &move) == CROWNHOP_PICK_MOVE && pick.from == -1);
    CHECK(move < n && moves[move].from == SQ(5, 4) && moves[move].to[0] == SQ(4, 3));
}

static void test_presses_make_a_chain_landing_by_landing(void) {
    struct crownhop g;
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    struct crownhop_pick pick;
    struct crownhop_board shown;
    uint32_t n, move = 99;
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(7, 0)] = CROWNHOP_AMBER;
    g.board.cell[SQ(6, 1)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 1)] = CROWNHOP_TEAL;
    n = crownhop_moves(&g.board, moves);
    crownhop_pick_clear(&pick);
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(7, 0), &move) == CROWNHOP_PICK_CHANGED);
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(3, 4), &move) == CROWNHOP_PICK_CHANGED && pick.from == -1); /* the second landing first: no */
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(7, 0), &move) == CROWNHOP_PICK_CHANGED);
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(5, 2), &move) == CROWNHOP_PICK_CHANGED && pick.steps == 1);
    CHECK(crownhop_pick_follows(&pick, &moves[0]) && crownhop_pick_follows(&pick, &moves[1])); /* both paths begin so */
    shown = g.board;
    crownhop_board_partway(&shown, &moves[0], pick.steps); /* half way: the man on its first landing, one piece gone */
    CHECK(shown.cell[SQ(5, 2)] == CROWNHOP_AMBER && shown.cell[SQ(7, 0)] == CROWNHOP_EMPTY && shown.cell[SQ(6, 1)] == CROWNHOP_EMPTY);
    CHECK(shown.cell[SQ(4, 3)] == CROWNHOP_TEAL && shown.cell[SQ(4, 1)] == CROWNHOP_TEAL && shown.turn == CROWNHOP_AMBER);
    CHECK(crownhop_pick_square(&pick, moves, n, SQ(3, 4), &move) == CROWNHOP_PICK_MOVE);
    CHECK(moves[move].steps == 2 && moves[move].to[1] == SQ(3, 4) && pick.from == -1);
}

static void test_presses_with_no_moves(void) {
    struct crownhop_pick pick;
    uint32_t move = 99;
    crownhop_pick_clear(&pick);
    CHECK(crownhop_pick_square(&pick, NULL, 0, SQ(5, 2), &move) == CROWNHOP_PICK_NOTHING && pick.from == -1 && move == 99);
    CHECK(crownhop_pick_square(&pick, NULL, 0, -1, &move) == CROWNHOP_PICK_NOTHING);
}

/* ── the computer player ──────────────────────────────────────────────── */

/* One game played out by the easygoing player against itself; at every
 * position the three strengths are asked, and each must answer with a legal
 * move and within the limit. How many positions were asked. */
static uint32_t ask_through_a_game(uint64_t seed, uint32_t node_limit) {
    struct gamekit_random r;
    struct crownhop g;
    uint32_t asked = 0;
    gamekit_random_seed(&r, seed);
    crownhop_new(&g);
    while (g.outcome == CROWNHOP_PLAYING) {
        struct crownhop_choice shrewd = crownhop_choose(&g.board, CROWNHOP_SHREWD, node_limit, &r);
        struct crownhop_choice keen = crownhop_choose(&g.board, CROWNHOP_KEEN, node_limit, &r);
        struct crownhop_choice easy = crownhop_choose(&g.board, CROWNHOP_EASYGOING, node_limit, &r);
        struct crownhop tried = g;
        CHECK(shrewd.found && crownhop_play(&tried, &shrewd.move) && shrewd.nodes <= node_limit);
        CHECK(shrewd.depth >= 0 && shrewd.depth <= CROWNHOP_DEEPEST);
        tried = g;
        CHECK(keen.found && crownhop_play(&tried, &keen.move) && keen.nodes == 0);
        CHECK(easy.found && crownhop_play(&g, &easy.move));
        asked++;
    }
    return asked;
}

static void test_the_computer_never_moves_illegally(void) {
    uint32_t asked = 0;
    for (uint64_t seed = 1; seed <= 6; seed++) {
        asked += ask_through_a_game(seed, 500u);
    }
    asked += ask_through_a_game(99, 0u); /* no position to make: still a legal move */
    asked += ask_through_a_game(100, 1u);
    asked += ask_through_a_game(101, 9u);
    CHECK(asked >= 300u);
}

static void test_the_computer_keeps_to_the_game_s_limit(void) {
    struct gamekit_random r;
    struct crownhop g;
    gamekit_random_seed(&r, 5);
    crownhop_new(&g);
    for (int ply = 0; ply < 12 && g.outcome == CROWNHOP_PLAYING; ply++) {
        struct crownhop_choice c = crownhop_choose(&g.board, CROWNHOP_SHREWD, CROWNHOP_NODE_LIMIT, &r);
        CHECK(c.found && c.nodes <= CROWNHOP_NODE_LIMIT && c.depth >= 1);
        CHECK(crownhop_play(&g, &c.move));
    }
}

static void test_the_keen_one_takes_the_most(void) {
    struct crownhop g;
    struct gamekit_random r = {3};
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(7, 0)] = CROWNHOP_AMBER;
    g.board.cell[SQ(6, 1)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 3)] = CROWNHOP_TEAL, g.board.cell[SQ(4, 1)] = CROWNHOP_TEAL;
    g.board.cell[SQ(2, 5)] = CROWNHOP_TEAL;
    for (int i = 0; i < 20; i++) {
        CHECK(crownhop_choose(&g.board, CROWNHOP_KEEN, 0, &r).move.steps == 3); /* the path of three, not the one of two */
    }
}

static void test_the_shrewd_one_does_not_give_a_piece_away(void) {
    struct crownhop g;
    struct gamekit_random r = {3};
    struct crownhop_choice c;
    empty_game(&g, CROWNHOP_AMBER);
    g.board.cell[SQ(5, 2)] = CROWNHOP_AMBER; /* to (4, 3) it would be jumped by the man on (3, 4); to (4, 1) it is safe */
    g.board.cell[SQ(3, 4)] = CROWNHOP_TEAL, g.board.cell[SQ(0, 1)] = CROWNHOP_TEAL;
    g.board.cell[SQ(7, 6)] = CROWNHOP_AMBER;
    c = crownhop_choose(&g.board, CROWNHOP_SHREWD, CROWNHOP_NODE_LIMIT, &r);
    CHECK(c.found && !(c.move.from == SQ(5, 2) && c.move.to[0] == SQ(4, 3)));
}

int main(void) {
    RUN(test_the_opening);
    RUN(test_a_man_steps_forward_only);
    RUN(test_a_jump_must_be_made);
    RUN(test_what_cannot_be_jumped);
    RUN(test_a_chain_of_jumps_goes_on);
    RUN(test_a_chain_may_branch);
    RUN(test_a_man_is_crowned_on_the_far_row);
    RUN(test_crowning_ends_the_move);
    RUN(test_a_king_jumps_both_ways);
    RUN(test_a_side_with_no_piece_has_lost);
    RUN(test_a_side_shut_in_has_lost);
    RUN(test_the_same_position_a_third_time_is_a_draw);
    RUN(test_the_same_squares_with_the_other_side_to_move_are_another_position);
    RUN(test_eighty_quiet_moves_are_a_draw);
    RUN(test_a_man_s_move_or_a_jump_starts_the_count_afresh);
    RUN(test_presses_make_a_step);
    RUN(test_presses_make_a_chain_landing_by_landing);
    RUN(test_presses_with_no_moves);
    RUN(test_the_computer_never_moves_illegally);
    RUN(test_the_computer_keeps_to_the_game_s_limit);
    RUN(test_the_keen_one_takes_the_most);
    RUN(test_the_shrewd_one_does_not_give_a_piece_away);
    return check_failures == 0 ? 0 : 1;
}
