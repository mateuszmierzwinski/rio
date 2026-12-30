/* kulki — the rules of Kulki, "five in a row": RIO's ball-lines puzzle.
 *
 * A board of nine by nine cells, balls of seven colours. The player moves one
 * ball a turn to an empty cell it can reach through empty cells, stepping
 * sideways and up and down. A straight line of five or more balls of one
 * colour through the ball just placed (across, down or on either diagonal)
 * is taken off and scores; a move that takes nothing off lets the three
 * balls that were announced fall on empty cells, and three more are
 * announced. The game is over when no cell is empty.
 *
 * No drawing and no files: the board, what a move does to it, and one step
 * back. The chance is a seeded source, so a seed and the same moves give the
 * same game. */
#ifndef RIO_GAMES_KULKI_H
#define RIO_GAMES_KULKI_H

#include <stdbool.h>
#include <stdint.h>

#include "dice.h"

#define KULKI_SIDE 9u
#define KULKI_CELLS (KULKI_SIDE * KULKI_SIDE)
#define KULKI_COLOURS 7u /* a ball is 1 .. KULKI_COLOURS */
#define KULKI_EMPTY 0u
#define KULKI_COMING 3u  /* balls announced, and falling after a move that took nothing off */
#define KULKI_OPENING 5u /* balls on a new board */
#define KULKI_LINE 5u    /* the shortest line that is taken off */

/* A game at one moment. A cell's number is its row times KULKI_SIDE plus its column. */
struct kulki_board {
    uint8_t cell[KULKI_CELLS];
    uint8_t coming[KULKI_COMING]; /* the colours that fall next */
    uint32_t score;
    struct dice dice;
    bool over;
};

struct kulki {
    struct kulki_board now;
    struct kulki_board before; /* as it was before the last move */
    bool can_undo;
};

enum kulki_moved {
    KULKI_MOVED,   /* the ball went there; nothing came off, so balls fell */
    KULKI_SCORED,  /* the ball went there and a line came off */
    KULKI_NO_BALL, /* nothing to move at `from` (or no such cell) */
    KULKI_TAKEN,   /* `to` is not empty (the ball's own cell included), or no such cell */
    KULKI_NO_WAY,  /* no way there through empty cells */
    KULKI_ENDED,   /* the game is over */
};

/* A new game from `seed`: KULKI_OPENING balls on the board, three announced, nothing to take back. */
void kulki_new(struct kulki *k, uint64_t seed);

/* The shortest way for the ball at `from` to the empty cell `to`, through
 * empty cells: the cells it passes written to `way`, `from` first and `to`
 * last, and how many they are. 0, and nothing written, when there is no ball
 * at `from`, `to` is not empty (so also when it is `from`), either is no
 * cell, or there is no way. */
uint32_t kulki_way(const struct kulki_board *b, uint32_t from, uint32_t to, uint8_t way[KULKI_CELLS]);

/* One move of the player's, and what follows from it (lines off, or balls
 * falling: a falling ball that completes a line takes it off too, and it
 * scores). What happened; the board is as it was unless it is KULKI_MOVED or
 * KULKI_SCORED, and then the move can be taken back once. */
enum kulki_moved kulki_move(struct kulki *k, uint32_t from, uint32_t to);

/* The last move taken back: board, score, the balls announced and the chance
 * as they were, so the same balls fall on the same cells again. False when
 * there is nothing to take back (a new game, or one step back already). */
bool kulki_undo(struct kulki *k);

/* What a line (or two that cross) of `balls` balls scores: 10 for five, more
 * for each ball above that (18, 28, 40, 54); 0 below five. */
uint32_t kulki_points(uint32_t balls);

/* How many cells are empty. */
uint32_t kulki_empty_cells(const struct kulki_board *b);

/* Every line of KULKI_LINE or more through the ball at `at` taken off, and
 * how many balls that was (a ball where two lines cross counts once); 0 for
 * an empty cell or none. For kulki_move, and open to tests. */
uint32_t kulki_take_lines(struct kulki_board *b, uint32_t at);

/* The announced balls put on empty cells picked by chance, as many of them
 * as there are empty cells, each taking off (and scoring) a line it
 * completes; three more announced; the game over when no cell is empty
 * after. For kulki_move, and open to tests. */
void kulki_drop(struct kulki_board *b);

#endif
