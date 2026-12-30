/* gamekit — what RIO's games share (plan E5.9): a board of square cells
 * (where each stands, which one a point is in), a glassy piece and tile, the
 * strip that says how the game stands, a random source seeded from the
 * system, and a computer player's search (minimax with alpha-beta, bounded
 * by a count of positions, over any game that can list a position's
 * successors).
 *
 * All of it is pure but the pictures (which only draw on a canvas) and the
 * one call that asks the system for a seed. */
#ifndef RIO_GAMEKIT_H
#define RIO_GAMEKIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

/* ── a board of square cells ──────────────────────────────────────────── */

struct gamekit_grid {
    int32_t x, y;       /* its top left in the window */
    int32_t cell;       /* a cell's side */
    int32_t cols, rows;
};

/* The largest board of cols x rows that fits in `room`, centred there, its
 * cells no larger than `largest`. A board that cannot fit (no room, or no
 * cells) has a cell of 0: nothing is drawn and no point is in it. */
struct gamekit_grid gamekit_grid_fit(struct canvas_rect room, int32_t cols, int32_t rows, int32_t largest);

/* Where cell (col, row) stands; of no size outside the board. */
struct canvas_rect gamekit_grid_cell(const struct gamekit_grid *g, int32_t col, int32_t row);

/* The cell the point (x, y) is in; false outside the board. */
bool gamekit_grid_at(const struct gamekit_grid *g, int32_t x, int32_t y, int32_t *col, int32_t *row);

/* Whether the button `bit` went down between two events' buttons. */
bool gamekit_pressed(uint32_t buttons, uint32_t before, uint32_t bit);

/* ── pictures ─────────────────────────────────────────────────────────── */

/* A cell's tile: a rounded plate a pixel inside the cell. */
void gamekit_tile(struct canvas *c, struct canvas_rect cell, canvas_color color);

/* A glassy round piece in the cell, `inset` pixels inside it: a soft shadow
 * under it, a rim, the body, and a light across its upper half. */
void gamekit_disc(struct canvas *c, struct canvas_rect cell, int32_t inset, canvas_color body, canvas_color rim);

/* A small round mark in the middle of the cell, `size` across (a hint, a
 * place a piece may go). */
void gamekit_dot(struct canvas *c, struct canvas_rect cell, int32_t size, canvas_color color);

/* The strip that says how the game stands: a plate with `left` at its left
 * in the ink and `right` at its right in the lesser ink. */
void gamekit_status(struct canvas *c, const struct canvas_font *font, struct canvas_rect strip, const char *left,
                    const char *right);

/* ── the random source ────────────────────────────────────────────────── */

struct gamekit_random {
    uint64_t state;
};

/* The same seed gives the same numbers (the tests' source). */
void gamekit_random_seed(struct gamekit_random *r, uint64_t seed);

/* Seeded from the system's random bytes, or from the clock without them. */
void gamekit_random_from_system(struct gamekit_random *r);

/* A number from 0 up to but not `below`; 0 for a `below` of 0. */
uint32_t gamekit_random_below(struct gamekit_random *r, uint32_t below);

/* Which of `count` scores is the highest; one of the equals at random.
 * 0 for none. */
uint32_t gamekit_pick_best(const int32_t *score, uint32_t count, struct gamekit_random *r);

/* ── the computer player's search ─────────────────────────────────────── */

#define GAMEKIT_POSITION_BYTES 72u /* the room a game's position may take */
#define GAMEKIT_BRANCHES 64u       /* the successors a position may have */
#define GAMEKIT_WORTH_MOST 1000000 /* no worth is beyond this, either way */

/* Room for one position of any game. */
struct gamekit_position {
    _Alignas(8) uint8_t bytes[GAMEKIT_POSITION_BYTES];
};

/* A game as the search sees it. A position is the game's own struct of at
 * most GAMEKIT_POSITION_BYTES, copied by value. */
struct gamekit_rules {
    /* The positions one move away, in the order of the game's list of
     * moves, written to `out` (GAMEKIT_BRANCHES of them at most); how many.
     * None when the game is over there. */
    uint32_t (*successors)(const void *position, struct gamekit_position *out);
    /* The side whose move it is. */
    int32_t (*to_move)(const void *position);
    /* What the position is worth to `side`; `ended`: it has no successor. */
    int32_t (*worth)(const void *position, int32_t side, bool ended);
};

struct gamekit_search {
    const struct gamekit_rules *rules;
    uint32_t node_limit; /* positions it may make, all told: its work is theirs, whether looked into or cut off */
    uint32_t nodes;      /* positions it made: never more than the limit */
    int32_t depth;       /* the deepest look it finished */
    int32_t side;        /* whose best move is sought */
    bool cut_short;      /* the limit ended a look before it was whole */
};

/* The best successor of `position` for the side to move, as its place in
 * the list of successors: looked for one move deep, then two, and so on to
 * `deepest`, while the node limit lasts; the answer is that of the deepest
 * look that was finished (the first successor when not even one was). 0 for
 * a position with none. */
uint32_t gamekit_search_best(struct gamekit_search *s, const void *position, int32_t deepest);

#endif
