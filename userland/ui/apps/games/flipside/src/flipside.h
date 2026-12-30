/* flipside — the rules of Flipside (plan E5.9), RIO's disc-flipping game
 * on a board of eight by eight: a disc is laid so that it closes a line of
 * the other side's discs between itself and one of the mover's own, and
 * every disc so closed in is turned over. No drawing and no files: the
 * board, the legal moves, a move made, passes, the end, and the computer
 * player at three strengths.
 *
 * Dark moves first. A side with no legal move passes; the game is over
 * when neither side has one (the board need not be full). */
#ifndef RIO_FLIPSIDE_H
#define RIO_FLIPSIDE_H

#include <stdbool.h>
#include <stdint.h>

#include "gamekit.h"

#define FLIPSIDE_SIDE 8
#define FLIPSIDE_SQUARES 64
/* Positions the strongest player may make for one move. The bound is a
 * count and not a clock, so the same position gets the same answer on any
 * machine; 20000 took 50 ms at the worst on the build host, which is taken
 * as under half a second on the board's 1.5 GHz core. */
#define FLIPSIDE_NODE_LIMIT 20000u
#define FLIPSIDE_DEEPEST 8         /* and the moves ahead it looks at most */

enum { FLIPSIDE_EMPTY = 0, FLIPSIDE_DARK = 1, FLIPSIDE_LIGHT = 2 };

enum flipside_strength {
    FLIPSIDE_EASYGOING, /* any legal move */
    FLIPSIDE_KEEN,      /* the move that turns the most discs now */
    FLIPSIDE_SHREWD,    /* looks ahead: minimax with alpha-beta, squares weighed by where they lie */
};

/* A position: copied by value, and small enough for gamekit's search. */
struct flipside {
    uint8_t cell[FLIPSIDE_SQUARES]; /* row by row from the top: square = row * 8 + column */
    uint8_t turn;   /* the side to move; the last mover once the game is over */
    uint8_t passed; /* the side that had no move after the last one and passed, or FLIPSIDE_EMPTY */
    bool over;
};

/* The opening: two discs of each side crossed in the middle, Dark to move. */
void flipside_new(struct flipside *g);

/* FLIPSIDE_LIGHT for FLIPSIDE_DARK and the other way. */
uint8_t flipside_other(uint8_t side);

/* The discs `side` would turn by laying one on `square`: 0 when the move is
 * not legal (the square is taken, off the board, or closes nothing in). */
uint32_t flipside_flips(const struct flipside *g, uint8_t side, int32_t square);

/* The squares `side` may lay a disc on, in rising order, into `square`
 * (room for FLIPSIDE_SQUARES); how many. */
uint32_t flipside_moves(const struct flipside *g, uint8_t side, uint8_t square[FLIPSIDE_SQUARES]);

/* The side to move lays a disc on `square`. False, and nothing changed,
 * when that is not legal or the game is over. After it the turn is the
 * other side's; or the same side's again when the other must pass
 * (`passed` says who); or the game is over. */
bool flipside_play(struct flipside *g, int32_t square);

uint32_t flipside_count(const struct flipside *g, uint8_t side);

/* What the computer found. */
struct flipside_choice {
    int32_t square;  /* its move, or -1 when it has none */
    uint32_t nodes;  /* positions the search made (0 for the two that do not look ahead) */
    int32_t depth;   /* moves ahead of the deepest look finished */
};

/* The computer's move for the side to move, at a strength, making no
 * more than `node_limit` positions (FLIPSIDE_NODE_LIMIT in the game). `r`
 * chooses among equals. Always a legal move when there is one. */
struct flipside_choice flipside_choose(const struct flipside *g, enum flipside_strength strength, uint32_t node_limit,
                                       struct gamekit_random *r);

#endif
