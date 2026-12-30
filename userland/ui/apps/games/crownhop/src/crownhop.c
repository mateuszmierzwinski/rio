#include "crownhop.h"

#include <string.h>

#define DIAGONALS 4
#define SIDE_BITS 3u
#define WON 100000 /* beyond any count of pieces */
#define MAN_WORTH 100
#define KING_WORTH 175

_Static_assert(sizeof(struct crownhop_board) <= GAMEKIT_POSITION_BYTES, "a board fits the search's room");

static const int8_t diagonal_col[DIAGONALS] = {-1, 1, -1, 1};
static const int8_t diagonal_row[DIAGONALS] = {-1, -1, 1, 1};

/* The moves of a position as they are found. */
struct move_list {
    struct crownhop_move *move;
    uint32_t count;
};

uint8_t crownhop_side_of(uint8_t piece) {
    return piece & SIDE_BITS;
}

uint8_t crownhop_other(uint8_t side) {
    return side == CROWNHOP_AMBER ? CROWNHOP_TEAL : CROWNHOP_AMBER;
}

static bool is_king(uint8_t piece) {
    return (piece & CROWNHOP_KING) != 0;
}

static bool is_dark_square(int32_t square) {
    return (square / CROWNHOP_SIDE + square % CROWNHOP_SIDE) % 2 == 1;
}

static uint64_t number_of(const struct crownhop_board *b);
static enum crownhop_outcome outcome_now(const struct crownhop *g);

/* A side's twelve men on the dark squares of three rows from `top`. */
static void stand_the_men(struct crownhop_board *b, int32_t top, uint8_t side) {
    for (int32_t at = top * CROWNHOP_SIDE; at < (top + 3) * CROWNHOP_SIDE; at++) {
        if (is_dark_square(at)) {
            b->cell[at] = side;
        }
    }
}

void crownhop_begin_from(struct crownhop *g, const struct crownhop_board *b) {
    memset(g, 0, sizeof *g);
    g->board = *b;
    g->seen[g->seen_count++] = number_of(b);
    g->outcome = outcome_now(g);
}

void crownhop_new(struct crownhop *g) {
    struct crownhop_board b = {.turn = CROWNHOP_AMBER};
    stand_the_men(&b, 0, CROWNHOP_TEAL);
    stand_the_men(&b, CROWNHOP_SIDE - 3, CROWNHOP_AMBER);
    crownhop_begin_from(g, &b);
}

/* ── the legal moves ──────────────────────────────────────────────────── */

static void add_move(struct move_list *list, const struct crownhop_move *m) {
    if (list->count < CROWNHOP_MOVES_MAX) {
        list->move[list->count++] = *m;
    }
}

/* The square `reach` squares from `at` along diagonal `d`, or -1 off the board. */
static int32_t square_along(int32_t at, int32_t d, int32_t reach) {
    int32_t col = at % CROWNHOP_SIDE + diagonal_col[d] * reach, row = at / CROWNHOP_SIDE + diagonal_row[d] * reach;
    bool on = col >= 0 && col < CROWNHOP_SIDE && row >= 0 && row < CROWNHOP_SIDE;
    return on ? row * CROWNHOP_SIDE + col : -1;
}

/* Whether a piece may go along diagonal `d`: a king any way, a man only
 * toward the other side's rows (Amber up the board, Teal down). */
static bool may_go(uint8_t piece, int32_t d) {
    if (is_king(piece)) {
        return true;
    }
    return crownhop_side_of(piece) == CROWNHOP_AMBER ? diagonal_row[d] < 0 : diagonal_row[d] > 0;
}

/* Whether a man landing on `square` is crowned: it reached the far row. */
static bool is_crowned_at(uint8_t piece, int32_t square) {
    int32_t far = crownhop_side_of(piece) == CROWNHOP_AMBER ? 0 : CROWNHOP_SIDE - 1;
    return !is_king(piece) && square / CROWNHOP_SIDE == far;
}

/* Whether the piece on `at` can jump along diagonal `d`: the other side's
 * piece next to it (`*over`) and the empty square behind that (`*land`). */
static bool can_jump(const struct crownhop_board *b, int32_t at, int32_t d, int32_t *over, int32_t *land) {
    uint8_t piece = b->cell[at];
    *over = square_along(at, d, 1);
    *land = square_along(at, d, 2);
    return may_go(piece, d) && *land >= 0 && b->cell[*land] == CROWNHOP_EMPTY &&
           crownhop_side_of(b->cell[*over]) == crownhop_other(crownhop_side_of(piece));
}

/* One jump made on a board being tried and added to the move being built.
 * True when it crowned the man: the move ends there. */
static bool make_jump(struct crownhop_board *b, struct crownhop_move *m, int32_t at, int32_t over, int32_t land) {
    uint8_t piece = b->cell[at];
    bool crowned = is_crowned_at(piece, land);
    b->cell[at] = b->cell[over] = CROWNHOP_EMPTY;
    b->cell[land] = crowned ? piece | CROWNHOP_KING : piece;
    m->to[m->steps] = (uint8_t)land;
    m->over[m->steps] = (uint8_t)over;
    m->steps++;
    return crowned;
}

/* Every chain of jumps that goes on from `at`, the piece having come there
 * by `so_far` on board `b` (what it took already gone): a chain is listed
 * where it can go no further, or where the man is crowned. */
static void list_jumps(struct move_list *list, const struct crownhop_board *b, int32_t at, const struct crownhop_move *so_far) {
    bool went_on = false;
    for (int32_t d = 0; d < DIAGONALS && so_far->steps < CROWNHOP_STEPS_MAX; d++) {
        struct crownhop_board next = *b;
        struct crownhop_move longer = *so_far;
        int32_t over = 0, land = 0;
        if (!can_jump(b, at, d, &over, &land)) {
            continue;
        }
        went_on = true;
        if (make_jump(&next, &longer, at, over, land)) {
            add_move(list, &longer);
        } else {
            list_jumps(list, &next, land, &longer);
        }
    }
    if (!went_on && so_far->steps > 0) {
        add_move(list, so_far);
    }
}

/* The steps of the piece on `at` to an empty neighbouring square. */
static void list_steps(struct move_list *list, const struct crownhop_board *b, int32_t at) {
    for (int32_t d = 0; d < DIAGONALS; d++) {
        int32_t land = square_along(at, d, 1);
        if (may_go(b->cell[at], d) && land >= 0 && b->cell[land] == CROWNHOP_EMPTY) {
            add_move(list, &(struct crownhop_move){.from = (uint8_t)at, .steps = 1, .to = {(uint8_t)land}});
        }
    }
}

uint32_t crownhop_moves(const struct crownhop_board *b, struct crownhop_move out[CROWNHOP_MOVES_MAX]) {
    struct move_list list = {out, 0};
    bool must_jump;
    for (int32_t at = 0; at < CROWNHOP_SQUARES; at++) {
        if (crownhop_side_of(b->cell[at]) == b->turn) {
            list_jumps(&list, b, at, &(struct crownhop_move){.from = (uint8_t)at, .capture = true});
        }
    }
    must_jump = list.count != 0;
    for (int32_t at = 0; at < CROWNHOP_SQUARES && !must_jump; at++) {
        if (crownhop_side_of(b->cell[at]) == b->turn) {
            list_steps(&list, b, at);
        }
    }
    return list.count;
}

void crownhop_board_partway(struct crownhop_board *b, const struct crownhop_move *m, uint32_t steps) {
    uint8_t piece = b->cell[m->from];
    uint32_t made = steps < m->steps ? steps : m->steps;
    int32_t to = made > 0 ? m->to[made - 1u] : m->from;
    b->cell[m->from] = CROWNHOP_EMPTY;
    for (uint32_t i = 0; i < made && m->capture; i++) {
        b->cell[m->over[i]] = CROWNHOP_EMPTY;
    }
    b->cell[to] = is_crowned_at(piece, to) ? piece | CROWNHOP_KING : piece;
}

void crownhop_board_apply(struct crownhop_board *b, const struct crownhop_move *m) {
    crownhop_board_partway(b, m, m->steps);
    b->turn = crownhop_other(b->turn);
}

/* ── a game ───────────────────────────────────────────────────────────── */

static bool same_move(const struct crownhop_move *a, const struct crownhop_move *b) {
    return a->from == b->from && a->steps == b->steps && a->capture == b->capture && memcmp(a->to, b->to, a->steps) == 0;
}

static bool is_legal(const struct crownhop_board *b, const struct crownhop_move *m) {
    struct crownhop_move legal[CROWNHOP_MOVES_MAX];
    uint32_t n = crownhop_moves(b, legal);
    for (uint32_t i = 0; i < n; i++) {
        if (same_move(&legal[i], m)) {
            return true;
        }
    }
    return false;
}

/* A position as one number (FNV-1a over the squares and the turn), to tell
 * whether it was there before. */
static uint64_t number_of(const struct crownhop_board *b) {
    uint64_t hash = 0xcbf29ce484222325u;
    for (int32_t at = 0; at < CROWNHOP_SQUARES; at++) {
        hash = (hash ^ b->cell[at]) * 0x100000001b3u;
    }
    return (hash ^ b->turn) * 0x100000001b3u;
}

/* The position after a move kept for the draws: a move that cannot be
 * undone (`quiet` false: something taken, or a man moved) starts the count
 * and the memory afresh, since nothing before it can come again. */
static void remember(struct crownhop *g, bool quiet) {
    if (!quiet) {
        g->quiet = 0, g->seen_count = 0;
    } else {
        g->quiet++;
    }
    if (g->seen_count < CROWNHOP_QUIET_LIMIT + 1u) {
        g->seen[g->seen_count++] = number_of(&g->board);
    }
}

/* How many times the position that is there now has been there. */
static uint32_t times_seen(const struct crownhop *g) {
    uint64_t now = number_of(&g->board);
    uint32_t times = 0;
    for (uint32_t i = 0; i < g->seen_count; i++) {
        times += g->seen[i] == now ? 1u : 0u;
    }
    return times;
}

static enum crownhop_outcome outcome_now(const struct crownhop *g) {
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    if (crownhop_moves(&g->board, moves) == 0) {
        return g->board.turn == CROWNHOP_AMBER ? CROWNHOP_TEAL_WON : CROWNHOP_AMBER_WON;
    }
    if (times_seen(g) >= 3) {
        return CROWNHOP_DRAWN_REPEATED;
    }
    return g->quiet >= CROWNHOP_QUIET_LIMIT ? CROWNHOP_DRAWN_QUIET : CROWNHOP_PLAYING;
}

bool crownhop_play(struct crownhop *g, const struct crownhop_move *m) {
    bool quiet;
    if (g->outcome != CROWNHOP_PLAYING || !is_legal(&g->board, m)) {
        return false;
    }
    quiet = !m->capture && is_king(g->board.cell[m->from]);
    crownhop_board_apply(&g->board, m);
    remember(g, quiet);
    g->outcome = outcome_now(g);
    return true;
}

/* ── the computer player ──────────────────────────────────────────────── */

/* What one piece on `square` is worth to its side: a king more than a man;
 * a man more the further up the board it is, and for guarding its own back
 * row; a king for standing in the middle. */
static int32_t piece_worth(uint8_t piece, int32_t square) {
    int32_t row = square / CROWNHOP_SIDE, col = square % CROWNHOP_SIDE;
    int32_t advanced = crownhop_side_of(piece) == CROWNHOP_AMBER ? CROWNHOP_SIDE - 1 - row : row;
    bool middle = row >= 2 && row <= 5 && col >= 2 && col <= 5;
    if (is_king(piece)) {
        return KING_WORTH + (middle ? 6 : 0);
    }
    return MAN_WORTH + 3 * advanced + (advanced == 0 ? 8 : 0);
}

/* gamekit's search: a side with no move has lost; else its pieces' worth less the other side's. */
static int32_t worth(const void *position, int32_t side, bool ended) {
    struct crownhop_board b;
    int32_t sum = 0;
    memcpy(&b, position, sizeof b);
    if (ended) {
        return b.turn == side ? -WON : WON;
    }
    for (int32_t at = 0; at < CROWNHOP_SQUARES; at++) {
        if (b.cell[at] != CROWNHOP_EMPTY) {
            sum += crownhop_side_of(b.cell[at]) == side ? piece_worth(b.cell[at], at) : -piece_worth(b.cell[at], at);
        }
    }
    return sum;
}

static int32_t to_move(const void *position) {
    struct crownhop_board b;
    memcpy(&b, position, sizeof b);
    return b.turn;
}

/* gamekit's search: the board after each legal move, in crownhop_moves' order. */
static uint32_t successors(const void *position, struct gamekit_position *out) {
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    struct crownhop_board b;
    uint32_t n;
    memcpy(&b, position, sizeof b);
    n = crownhop_moves(&b, moves);
    for (uint32_t i = 0; i < n; i++) {
        struct crownhop_board next = b;
        crownhop_board_apply(&next, &moves[i]);
        memcpy(out[i].bytes, &next, sizeof next);
    }
    return n;
}

static const struct gamekit_rules rules = {.successors = successors, .to_move = to_move, .worth = worth};

/* The move that takes the most pieces at once. */
static uint32_t greediest(const struct crownhop_move *moves, uint32_t n, struct gamekit_random *r) {
    int32_t taken[CROWNHOP_MOVES_MAX];
    for (uint32_t i = 0; i < n; i++) {
        taken[i] = moves[i].capture ? moves[i].steps : 0;
    }
    return gamekit_pick_best(taken, n, r);
}

struct crownhop_choice crownhop_choose(const struct crownhop_board *b, enum crownhop_strength strength, uint32_t node_limit,
                                       struct gamekit_random *r) {
    struct gamekit_search search = {.rules = &rules, .node_limit = node_limit};
    struct crownhop_move moves[CROWNHOP_MOVES_MAX];
    struct gamekit_position root;
    uint32_t n = crownhop_moves(b, moves), pick;
    if (n == 0) {
        return (struct crownhop_choice){.found = false};
    }
    switch (strength) {
    case CROWNHOP_SHREWD:
        memcpy(root.bytes, b, sizeof *b);
        pick = gamekit_search_best(&search, root.bytes, CROWNHOP_DEEPEST);
        break;
    case CROWNHOP_KEEN:
        pick = greediest(moves, n, r);
        break;
    default:
        pick = gamekit_random_below(r, n);
        break;
    }
    return (struct crownhop_choice){.found = true, .move = moves[pick < n ? pick : 0], .nodes = search.nodes, .depth = search.depth};
}

/* ── a person's presses ───────────────────────────────────────────────── */

void crownhop_pick_clear(struct crownhop_pick *p) {
    *p = (struct crownhop_pick){.from = -1};
}

bool crownhop_pick_follows(const struct crownhop_pick *p, const struct crownhop_move *m) {
    return p->from == (int32_t)m->from && p->steps <= m->steps && memcmp(p->to, m->to, p->steps) == 0;
}

/* The place of the first move that begins as the pick does, or `count`. */
static uint32_t first_following(const struct crownhop_pick *p, const struct crownhop_move *moves, uint32_t count) {
    uint32_t i = 0;
    while (i < count && !crownhop_pick_follows(p, &moves[i])) {
        i++;
    }
    return i;
}

/* `square` taken as the next landing of the piece picked up, when a legal
 * move goes on that way. A chain cannot both end on a square and go on
 * from it, so the first move found says whether the move is whole. */
static enum crownhop_picked land_on(struct crownhop_pick *p, const struct crownhop_move *moves, uint32_t count,
                                    int32_t square, uint32_t *move) {
    struct crownhop_pick longer = *p;
    uint32_t found;
    if (p->from < 0 || p->steps >= CROWNHOP_STEPS_MAX) {
        return CROWNHOP_PICK_NOTHING;
    }
    longer.to[longer.steps++] = (uint8_t)square;
    found = first_following(&longer, moves, count);
    if (found == count) {
        return CROWNHOP_PICK_NOTHING;
    }
    *p = longer;
    if (moves[found].steps != longer.steps) {
        return CROWNHOP_PICK_CHANGED;
    }
    *move = found;
    crownhop_pick_clear(p);
    return CROWNHOP_PICK_MOVE;
}

enum crownhop_picked crownhop_pick_square(struct crownhop_pick *p, const struct crownhop_move *moves, uint32_t count,
                                          int32_t square, uint32_t *move) {
    struct crownhop_pick fresh = {.from = square};
    enum crownhop_picked landed = land_on(p, moves, count, square, move);
    bool had = p->from >= 0;
    if (landed != CROWNHOP_PICK_NOTHING) {
        return landed;
    }
    if (square >= 0 && first_following(&fresh, moves, count) != count) {
        *p = fresh;
        return CROWNHOP_PICK_CHANGED;
    }
    crownhop_pick_clear(p);
    return had ? CROWNHOP_PICK_CHANGED : CROWNHOP_PICK_NOTHING;
}
