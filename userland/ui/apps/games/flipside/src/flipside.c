#include "flipside.h"

#include <string.h>

#define DIRECTIONS 8
#define WON 10000 /* a finished game's worth a disc of the margin: beyond any weighing of squares */

_Static_assert(sizeof(struct flipside) <= GAMEKIT_POSITION_BYTES, "a position fits the search's room");

static const int8_t step_col[DIRECTIONS] = {-1, 0, 1, -1, 1, -1, 0, 1};
static const int8_t step_row[DIRECTIONS] = {-1, -1, -1, 0, 0, 1, 1, 1};

void flipside_new(struct flipside *g) {
    memset(g, 0, sizeof *g);
    g->cell[3 * FLIPSIDE_SIDE + 3] = g->cell[4 * FLIPSIDE_SIDE + 4] = FLIPSIDE_LIGHT;
    g->cell[3 * FLIPSIDE_SIDE + 4] = g->cell[4 * FLIPSIDE_SIDE + 3] = FLIPSIDE_DARK;
    g->turn = FLIPSIDE_DARK;
}

uint8_t flipside_other(uint8_t side) {
    return side == FLIPSIDE_DARK ? FLIPSIDE_LIGHT : FLIPSIDE_DARK;
}

static bool on_the_board(int32_t col, int32_t row) {
    return col >= 0 && col < FLIPSIDE_SIDE && row >= 0 && row < FLIPSIDE_SIDE;
}

/* The other side's discs in a row from `square` in direction `d` that end
 * at one of `side`'s own: those a disc laid on `square` closes in that way. */
static uint32_t closed_in(const struct flipside *g, uint8_t side, int32_t square, int32_t d) {
    int32_t col = square % FLIPSIDE_SIDE + step_col[d], row = square / FLIPSIDE_SIDE + step_row[d];
    uint32_t run = 0;
    while (on_the_board(col, row) && g->cell[row * FLIPSIDE_SIDE + col] == flipside_other(side)) {
        col += step_col[d], row += step_row[d];
        run++;
    }
    return on_the_board(col, row) && g->cell[row * FLIPSIDE_SIDE + col] == side ? run : 0;
}

uint32_t flipside_flips(const struct flipside *g, uint8_t side, int32_t square) {
    uint32_t flips = 0;
    if (square < 0 || square >= FLIPSIDE_SQUARES || g->cell[square] != FLIPSIDE_EMPTY) {
        return 0;
    }
    for (int32_t d = 0; d < DIRECTIONS; d++) {
        flips += closed_in(g, side, square, d);
    }
    return flips;
}

uint32_t flipside_moves(const struct flipside *g, uint8_t side, uint8_t square[FLIPSIDE_SQUARES]) {
    uint32_t n = 0;
    for (int32_t at = 0; at < FLIPSIDE_SQUARES; at++) {
        if (flipside_flips(g, side, at) != 0) {
            square[n++] = (uint8_t)at;
        }
    }
    return n;
}

static bool can_move(const struct flipside *g, uint8_t side) {
    for (int32_t at = 0; at < FLIPSIDE_SQUARES; at++) {
        if (flipside_flips(g, side, at) != 0) {
            return true;
        }
    }
    return false;
}

/* The disc laid and every line it closes turned to `side`. */
static void lay_and_turn(struct flipside *g, uint8_t side, int32_t square) {
    for (int32_t d = 0; d < DIRECTIONS; d++) {
        int32_t at = square;
        for (uint32_t left = closed_in(g, side, square, d); left > 0; left--) {
            at += step_row[d] * FLIPSIDE_SIDE + step_col[d];
            g->cell[at] = side;
        }
    }
    g->cell[square] = side;
}

/* Whose move it is after `mover`'s: the other's, or the mover's again when
 * the other must pass, or nobody's. */
static void pass_the_turn(struct flipside *g, uint8_t mover) {
    uint8_t other = flipside_other(mover);
    g->passed = FLIPSIDE_EMPTY;
    if (can_move(g, other)) {
        g->turn = other;
    } else if (can_move(g, mover)) {
        g->passed = other;
    } else {
        g->over = true;
    }
}

bool flipside_play(struct flipside *g, int32_t square) {
    uint8_t mover = g->turn;
    if (g->over || flipside_flips(g, mover, square) == 0) {
        return false;
    }
    lay_and_turn(g, mover, square);
    pass_the_turn(g, mover);
    return true;
}

uint32_t flipside_count(const struct flipside *g, uint8_t side) {
    uint32_t n = 0;
    for (int32_t at = 0; at < FLIPSIDE_SQUARES; at++) {
        n += g->cell[at] == side ? 1u : 0u;
    }
    return n;
}

/* ── the computer player ──────────────────────────────────────────────── */

/* What a square is worth to hold: a corner cannot be turned back and is
 * worth most, the squares that give a corner away cost, edges are good. */
static const int8_t weight[FLIPSIDE_SQUARES] = {
    60, -14, 9, 5, 5, 9, -14, 60,
    -14, -22, -2, -1, -1, -2, -22, -14,
    9, -2, 3, 1, 1, 3, -2, 9,
    5, -1, 1, 0, 0, 1, -1, 5,
    5, -1, 1, 0, 0, 1, -1, 5,
    9, -2, 3, 1, 1, 3, -2, 9,
    -14, -22, -2, -1, -1, -2, -22, -14,
    60, -14, 9, 5, 5, 9, -14, 60,
};

/* The squares `side` holds, weighed, less the other side's. */
static int32_t squares_held(const struct flipside *g, uint8_t side) {
    int32_t worth = 0;
    for (int32_t at = 0; at < FLIPSIDE_SQUARES; at++) {
        if (g->cell[at] != FLIPSIDE_EMPTY) {
            worth += g->cell[at] == side ? weight[at] : -weight[at];
        }
    }
    return worth;
}

/* gamekit's search: a finished game is worth its margin in discs; one
 * under way the squares held, and four a move the mover has more to choose from. */
static int32_t worth(const void *position, int32_t side, bool ended) {
    struct flipside g;
    uint8_t mine = (uint8_t)side, other = flipside_other(mine), moves[FLIPSIDE_SQUARES];
    memcpy(&g, position, sizeof g);
    if (ended || g.over) {
        return WON * ((int32_t)flipside_count(&g, mine) - (int32_t)flipside_count(&g, other));
    }
    return squares_held(&g, mine) +
           4 * ((int32_t)flipside_moves(&g, mine, moves) - (int32_t)flipside_moves(&g, other, moves));
}

static int32_t to_move(const void *position) {
    struct flipside g;
    memcpy(&g, position, sizeof g);
    return g.turn;
}

/* gamekit's search: the position after each legal move, in flipside_moves' order. */
static uint32_t successors(const void *position, struct gamekit_position *out) {
    struct flipside g;
    uint8_t moves[FLIPSIDE_SQUARES];
    uint32_t n;
    memcpy(&g, position, sizeof g);
    n = g.over ? 0 : flipside_moves(&g, g.turn, moves);
    for (uint32_t i = 0; i < n; i++) {
        struct flipside next = g;
        (void)flipside_play(&next, moves[i]);
        memcpy(out[i].bytes, &next, sizeof next);
    }
    return n;
}

static const struct gamekit_rules rules = {.successors = successors, .to_move = to_move, .worth = worth};

/* The move that turns the most discs at once. */
static uint32_t greediest(const struct flipside *g, const uint8_t *moves, uint32_t n, struct gamekit_random *r) {
    int32_t flips[FLIPSIDE_SQUARES];
    for (uint32_t i = 0; i < n; i++) {
        flips[i] = (int32_t)flipside_flips(g, g->turn, moves[i]);
    }
    return gamekit_pick_best(flips, n, r);
}

struct flipside_choice flipside_choose(const struct flipside *g, enum flipside_strength strength, uint32_t node_limit,
                                       struct gamekit_random *r) {
    struct gamekit_search search = {.rules = &rules, .node_limit = node_limit};
    struct gamekit_position root;
    uint8_t moves[FLIPSIDE_SQUARES];
    uint32_t n = g->over ? 0 : flipside_moves(g, g->turn, moves), pick;
    if (n == 0) {
        return (struct flipside_choice){.square = -1};
    }
    switch (strength) {
    case FLIPSIDE_SHREWD:
        memcpy(root.bytes, g, sizeof *g);
        pick = gamekit_search_best(&search, root.bytes, FLIPSIDE_DEEPEST);
        break;
    case FLIPSIDE_KEEN:
        pick = greediest(g, moves, n, r);
        break;
    default:
        pick = gamekit_random_below(r, n);
        break;
    }
    return (struct flipside_choice){.square = moves[pick < n ? pick : 0], .nodes = search.nodes, .depth = search.depth};
}
