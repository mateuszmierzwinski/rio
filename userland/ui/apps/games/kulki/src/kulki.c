#include "kulki.h"

#include <string.h>

#define NO_CELL 0xffu

/* The four directions a line lies in: across, down, and the two diagonals. */
static const int8_t line_step[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};

/* The four cells beside one: a ball steps sideways and up and down. */
static const int8_t way_step[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

/* The cell `steps` times (dx, dy) from `at`, or NO_CELL past the board's edge. */
static uint32_t cell_towards(uint32_t at, int32_t dx, int32_t dy, int32_t steps) {
    int32_t x = (int32_t)(at % KULKI_SIDE) + dx * steps, y = (int32_t)(at / KULKI_SIDE) + dy * steps;
    if (x < 0 || y < 0 || x >= (int32_t)KULKI_SIDE || y >= (int32_t)KULKI_SIDE) {
        return NO_CELL;
    }
    return (uint32_t)y * KULKI_SIDE + (uint32_t)x;
}

uint32_t kulki_empty_cells(const struct kulki_board *b) {
    uint32_t empty = 0;
    for (uint32_t i = 0; i < KULKI_CELLS; i++) {
        empty += b->cell[i] == KULKI_EMPTY ? 1u : 0u;
    }
    return empty;
}

uint32_t kulki_points(uint32_t balls) {
    return balls >= KULKI_LINE ? balls * (balls - 3u) : 0;
}

/* ── the way ───────────────────────────────────────────────────────────── */

/* A search outwards from the target: `next[c]` is the cell after `c` on the
 * shortest way to the target, NO_CELL where the search has not come. */
struct search {
    uint8_t next[KULKI_CELLS];
    uint8_t queue[KULKI_CELLS];
    uint32_t head, tail;
};

/* The cells beside `at` that the search has not seen: an empty one joins the
 * queue, and `from` (the ball itself) is marked without joining. */
static void spread(struct search *s, const struct kulki_board *b, uint32_t at, uint32_t from) {
    for (uint32_t d = 0; d < 4u; d++) {
        uint32_t beside = cell_towards(at, way_step[d][0], way_step[d][1], 1);
        if (beside == NO_CELL || s->next[beside] != NO_CELL) {
            continue;
        }
        if (b->cell[beside] == KULKI_EMPTY) {
            s->next[beside] = (uint8_t)at;
            s->queue[s->tail++] = (uint8_t)beside;
        } else if (beside == from) {
            s->next[beside] = (uint8_t)at;
        }
    }
}

/* The search run from `to` until it comes to `from` or has nowhere left to go. */
static void search_from(struct search *s, const struct kulki_board *b, uint32_t from, uint32_t to) {
    memset(s->next, NO_CELL, sizeof s->next);
    s->head = s->tail = 0;
    s->next[to] = (uint8_t)to;
    s->queue[s->tail++] = (uint8_t)to;
    while (s->head < s->tail && s->next[from] == NO_CELL) {
        spread(s, b, s->queue[s->head++], from);
    }
}

/* Whether a ball could be moved from `from` to `to` at all, the way aside. */
static bool can_start(const struct kulki_board *b, uint32_t from, uint32_t to) {
    return from < KULKI_CELLS && to < KULKI_CELLS && b->cell[from] != KULKI_EMPTY && b->cell[to] == KULKI_EMPTY;
}

uint32_t kulki_way(const struct kulki_board *b, uint32_t from, uint32_t to, uint8_t way[KULKI_CELLS]) {
    struct search s;
    uint32_t cells = 0, at = from;
    if (!can_start(b, from, to)) {
        return 0;
    }
    search_from(&s, b, from, to);
    if (s.next[from] == NO_CELL) {
        return 0;
    }
    while (at != to) {
        way[cells++] = (uint8_t)at;
        at = s.next[at];
    }
    way[cells++] = (uint8_t)to;
    return cells;
}

/* ── lines ─────────────────────────────────────────────────────────────── */

/* How many balls of the colour at `at` follow it without a gap in direction (dx, dy). */
static uint32_t run_towards(const struct kulki_board *b, uint32_t at, int32_t dx, int32_t dy) {
    uint32_t run = 0, cell = cell_towards(at, dx, dy, 1);
    while (cell != NO_CELL && b->cell[cell] == b->cell[at]) {
        run++;
        cell = cell_towards(at, dx, dy, (int32_t)run + 1);
    }
    return run;
}

/* The line through `at` in direction (dx, dy) marked in `off`, when it is long enough to come off. */
static void mark_line(const struct kulki_board *b, uint32_t at, int32_t dx, int32_t dy, bool off[KULKI_CELLS]) {
    int32_t ahead = (int32_t)run_towards(b, at, dx, dy), behind = (int32_t)run_towards(b, at, -dx, -dy);
    if ((uint32_t)(ahead + behind) + 1u < KULKI_LINE) {
        return;
    }
    for (int32_t i = -behind; i <= ahead; i++) {
        off[cell_towards(at, dx, dy, i)] = true;
    }
}

uint32_t kulki_take_lines(struct kulki_board *b, uint32_t at) {
    bool off[KULKI_CELLS] = {false};
    uint32_t taken = 0;
    if (at >= KULKI_CELLS || b->cell[at] == KULKI_EMPTY) {
        return 0;
    }
    for (uint32_t d = 0; d < 4u; d++) {
        mark_line(b, at, line_step[d][0], line_step[d][1], off);
    }
    for (uint32_t i = 0; i < KULKI_CELLS; i++) {
        if (off[i]) {
            b->cell[i] = KULKI_EMPTY;
            taken++;
        }
    }
    return taken;
}

/* ── balls falling ─────────────────────────────────────────────────────── */

/* The empty cell that is number `which` among the empty ones, counted from the first cell; NO_CELL past the last. */
static uint32_t empty_cell_number(const struct kulki_board *b, uint32_t which) {
    for (uint32_t i = 0; i < KULKI_CELLS; i++) {
        if (b->cell[i] == KULKI_EMPTY && which-- == 0) {
            return i;
        }
    }
    return NO_CELL;
}

/* A ball of `colour` on an empty cell picked by chance; the lines it completes come off and score. False when the board is full. */
static bool put_by_chance(struct kulki_board *b, uint8_t colour) {
    uint32_t empty = kulki_empty_cells(b), at;
    if (empty == 0) {
        return false;
    }
    at = empty_cell_number(b, dice_below(&b->dice, empty));
    b->cell[at] = colour;
    b->score += kulki_points(kulki_take_lines(b, at));
    return true;
}

/* Three colours picked by chance and announced. */
static void announce(struct kulki_board *b) {
    for (uint32_t i = 0; i < KULKI_COMING; i++) {
        b->coming[i] = (uint8_t)(1u + dice_below(&b->dice, KULKI_COLOURS));
    }
}

void kulki_drop(struct kulki_board *b) {
    for (uint32_t i = 0; i < KULKI_COMING; i++) {
        if (!put_by_chance(b, b->coming[i])) {
            break;
        }
    }
    announce(b);
    b->over = kulki_empty_cells(b) == 0;
}

/* ── the game ──────────────────────────────────────────────────────────── */

void kulki_new(struct kulki *k, uint64_t seed) {
    memset(k, 0, sizeof *k);
    dice_seed(&k->now.dice, seed);
    announce(&k->now);
    for (uint32_t i = 0; i < KULKI_OPENING; i++) {
        (void)put_by_chance(&k->now, (uint8_t)(1u + dice_below(&k->now.dice, KULKI_COLOURS)));
    }
    k->now.score = 0;
}

/* Why the ball at `from` cannot go to `to`, or KULKI_MOVED when it can. */
static enum kulki_moved refusal(const struct kulki_board *b, uint32_t from, uint32_t to) {
    uint8_t way[KULKI_CELLS];
    if (b->over) {
        return KULKI_ENDED;
    }
    if (from >= KULKI_CELLS || b->cell[from] == KULKI_EMPTY) {
        return KULKI_NO_BALL;
    }
    if (to >= KULKI_CELLS || b->cell[to] != KULKI_EMPTY) {
        return KULKI_TAKEN;
    }
    return kulki_way(b, from, to, way) != 0 ? KULKI_MOVED : KULKI_NO_WAY;
}

enum kulki_moved kulki_move(struct kulki *k, uint32_t from, uint32_t to) {
    enum kulki_moved why = refusal(&k->now, from, to);
    uint32_t taken;
    if (why != KULKI_MOVED) {
        return why;
    }
    k->before = k->now;
    k->can_undo = true;
    k->now.cell[to] = k->now.cell[from];
    k->now.cell[from] = KULKI_EMPTY;
    taken = kulki_take_lines(&k->now, to);
    if (taken != 0) {
        k->now.score += kulki_points(taken);
        return KULKI_SCORED;
    }
    kulki_drop(&k->now);
    return KULKI_MOVED;
}

bool kulki_undo(struct kulki *k) {
    if (!k->can_undo) {
        return false;
    }
    k->now = k->before;
    k->can_undo = false;
    return true;
}
