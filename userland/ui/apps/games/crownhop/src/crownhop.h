/* crownhop — the rules of Crownhop (plan E5.9), RIO's draughts game on a
 * board of eight by eight, by the common English rules. No drawing and no
 * files: the board, the legal moves, a move made, the end, the computer
 * player at three strengths, and what a person's presses on squares choose.
 *
 * The rules as they are here:
 *  - Pieces stand and move on the dark squares only. Amber stands at the
 *    foot of the board, moves up it, and moves first; Teal moves down.
 *  - A man moves one square diagonally forward. A king moves one square
 *    diagonally either way.
 *  - A piece jumps a neighbouring piece of the other side onto the empty
 *    square behind it and takes it; men jump forward only. A jump is
 *    compulsory: when any is there, only jumps are legal. A piece that can
 *    jump again from where it landed must go on; which of several jumps or
 *    paths to take is the mover's to choose (the longest is not demanded).
 *  - A man that reaches the far row is crowned a king and its move ends
 *    there, even if as a king it could jump on.
 *  - The side to move that has no legal move (no pieces, or all blocked)
 *    has lost.
 *  - A draw: the same position with the same side to move for the third
 *    time; or CROWNHOP_QUIET_LIMIT moves of single sides in a row (40
 *    each) with no piece taken and no man moved. */
#ifndef RIO_CROWNHOP_H
#define RIO_CROWNHOP_H

#include <stdbool.h>
#include <stdint.h>

#include "gamekit.h"

#define CROWNHOP_SIDE 8
#define CROWNHOP_SQUARES 64
#define CROWNHOP_STEPS_MAX 12                /* the jumps of one move: a side has twelve pieces to lose */
#define CROWNHOP_MOVES_MAX GAMEKIT_BRANCHES  /* the legal moves of a position that are listed */
#define CROWNHOP_QUIET_LIMIT 80u
#define CROWNHOP_NODE_LIMIT 20000u /* positions the strongest player may make for one move (flipside.h says how it was chosen) */
#define CROWNHOP_DEEPEST 10        /* and the moves ahead it looks at most */

/* A square holds nothing, or a side's piece, a king with CROWNHOP_KING added. */
enum { CROWNHOP_EMPTY = 0, CROWNHOP_AMBER = 1, CROWNHOP_TEAL = 2, CROWNHOP_KING = 4 };

/* Where the pieces are and whose move it is: copied by value, and small
 * enough for gamekit's search. */
struct crownhop_board {
    uint8_t cell[CROWNHOP_SQUARES]; /* row by row from the top: square = row * 8 + column */
    uint8_t turn;
};

/* One whole move: a step to a neighbouring square, or a chain of jumps. */
struct crownhop_move {
    uint8_t from;
    uint8_t steps;   /* squares landed on: 1 for a step, a jump's count of jumps */
    bool capture;
    uint8_t to[CROWNHOP_STEPS_MAX];   /* each landing in turn */
    uint8_t over[CROWNHOP_STEPS_MAX]; /* the piece each jump takes (jumps only) */
};

enum crownhop_outcome {
    CROWNHOP_PLAYING,
    CROWNHOP_AMBER_WON,
    CROWNHOP_TEAL_WON,
    CROWNHOP_DRAWN_REPEATED, /* the same position a third time */
    CROWNHOP_DRAWN_QUIET,    /* CROWNHOP_QUIET_LIMIT moves with nothing taken and no man moved */
};

struct crownhop {
    struct crownhop_board board;
    enum crownhop_outcome outcome;
    uint32_t quiet; /* moves in a row with nothing taken and no man moved */
    uint64_t seen[CROWNHOP_QUIET_LIMIT + 1u]; /* the positions since the last move that cannot be undone (that move's own first), each as a number */
    uint32_t seen_count;
};

/* Twelve men a side on the dark squares of their three rows, Amber to move. */
void crownhop_new(struct crownhop *g);

/* A game that begins from any position (a problem set up, a test): the
 * position counts as seen once, and the outcome is set at once when the
 * side to move has no move. */
void crownhop_begin_from(struct crownhop *g, const struct crownhop_board *b);

/* The side of a square's piece (CROWNHOP_EMPTY for none), and the other side. */
uint8_t crownhop_side_of(uint8_t piece);
uint8_t crownhop_other(uint8_t side);

/* The legal moves of the side to move into `out` (room for
 * CROWNHOP_MOVES_MAX); how many. Only jumps when there is any jump. */
uint32_t crownhop_moves(const struct crownhop_board *b, struct crownhop_move out[CROWNHOP_MOVES_MAX]);

/* The move carried out on a board: the piece moved, what it jumped taken,
 * a man crowned on the far row, the turn passed. The move must be one of
 * the board's legal ones. */
void crownhop_board_apply(struct crownhop_board *b, const struct crownhop_move *m);

/* The board as it looks with only the first `steps` landings of a move
 * made, the turn not passed: what is shown while a person is half way
 * through a chain of jumps. */
void crownhop_board_partway(struct crownhop_board *b, const struct crownhop_move *m, uint32_t steps);

/* The side to move makes a move. False, and nothing changed, when it is not
 * one of the legal moves or the game is over. Sets the outcome. */
bool crownhop_play(struct crownhop *g, const struct crownhop_move *m);

/* ── the computer player ──────────────────────────────────────────────── */

enum crownhop_strength {
    CROWNHOP_EASYGOING, /* any legal move */
    CROWNHOP_KEEN,      /* the move that takes the most pieces now */
    CROWNHOP_SHREWD,    /* looks ahead: minimax with alpha-beta, pieces weighed by kind and place */
};

struct crownhop_choice {
    bool found;      /* false when the side to move has no move */
    struct crownhop_move move;
    uint32_t nodes;  /* positions the search made (0 for the two that do not look ahead) */
    int32_t depth;   /* moves ahead of the deepest look finished */
};

/* The computer's move for the side to move, at a strength, making no
 * more than `node_limit` positions (CROWNHOP_NODE_LIMIT in the game). `r`
 * chooses among equals. Always a legal move when there is one. */
struct crownhop_choice crownhop_choose(const struct crownhop_board *b, enum crownhop_strength strength, uint32_t node_limit,
                                       struct gamekit_random *r);

/* ── a person's presses ───────────────────────────────────────────────── */

/* The piece a person picked up and the landings pressed so far. */
struct crownhop_pick {
    int32_t from; /* -1: none */
    uint32_t steps;
    uint8_t to[CROWNHOP_STEPS_MAX];
};

enum crownhop_picked {
    CROWNHOP_PICK_NOTHING, /* the press meant nothing */
    CROWNHOP_PICK_CHANGED, /* a piece picked up or put down, or a landing added */
    CROWNHOP_PICK_MOVE,    /* a whole legal move was pressed out */
};

void crownhop_pick_clear(struct crownhop_pick *p);

/* Whether a move begins as the pick does: from its piece, by its landings. */
bool crownhop_pick_follows(const struct crownhop_pick *p, const struct crownhop_move *m);

/* A press on `square` with these legal moves: the next landing of the piece
 * picked up (the whole move, when that ends one: its place into `*move`
 * and the pick cleared); else a piece that can move is picked up; else the
 * pick is put down. */
enum crownhop_picked crownhop_pick_square(struct crownhop_pick *p, const struct crownhop_move *moves, uint32_t count,
                                          int32_t square, uint32_t *move);

#endif
