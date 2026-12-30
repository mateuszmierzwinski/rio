#define _GNU_SOURCE
#include "gamekit.h"

#include <sys/random.h>
#include <time.h>

#include "effects.h"
#include "look.h"

#define STATUS_PX 14.0f
#define STATUS_SIDE 14 /* the strip's words from its ends */

/* ── a board of square cells ──────────────────────────────────────────── */

static int32_t smaller(int32_t a, int32_t b) {
    return a < b ? a : b;
}

static int32_t larger(int32_t a, int32_t b) {
    return a > b ? a : b;
}

struct gamekit_grid gamekit_grid_fit(struct canvas_rect room, int32_t cols, int32_t rows, int32_t largest) {
    struct gamekit_grid g = {.cols = cols, .rows = rows};
    if (cols <= 0 || rows <= 0 || room.w <= 0 || room.h <= 0) {
        return (struct gamekit_grid){.x = room.x, .y = room.y};
    }
    g.cell = larger(0, smaller(largest, smaller(room.w / cols, room.h / rows)));
    g.x = room.x + (room.w - g.cell * cols) / 2;
    g.y = room.y + (room.h - g.cell * rows) / 2;
    return g;
}

static bool on_the_board(const struct gamekit_grid *g, int32_t col, int32_t row) {
    return g->cell > 0 && col >= 0 && col < g->cols && row >= 0 && row < g->rows;
}

struct canvas_rect gamekit_grid_cell(const struct gamekit_grid *g, int32_t col, int32_t row) {
    if (!on_the_board(g, col, row)) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){g->x + col * g->cell, g->y + row * g->cell, g->cell, g->cell};
}

bool gamekit_grid_at(const struct gamekit_grid *g, int32_t x, int32_t y, int32_t *col, int32_t *row) {
    if (g->cell <= 0 || x < g->x || y < g->y) {
        return false;
    }
    *col = (x - g->x) / g->cell;
    *row = (y - g->y) / g->cell;
    return on_the_board(g, *col, *row);
}

bool gamekit_pressed(uint32_t buttons, uint32_t before, uint32_t bit) {
    return (buttons & bit) != 0 && (before & bit) == 0;
}

/* ── pictures ─────────────────────────────────────────────────────────── */

/* `r` with `by` pixels taken from each side. */
static struct canvas_rect shrunk(struct canvas_rect r, int32_t by) {
    return (struct canvas_rect){r.x + by, r.y + by, larger(0, r.w - 2 * by), larger(0, r.h - 2 * by)};
}

/* A filled circle: a rounded rectangle all corner. */
static void circle(struct canvas *c, struct canvas_rect box, canvas_color color) {
    canvas_round_rect(c, box, larger(box.w, box.h), color);
}

void gamekit_tile(struct canvas *c, struct canvas_rect cell, canvas_color color) {
    canvas_round_rect(c, shrunk(cell, 1), cell.w / 7, color);
}

void gamekit_disc(struct canvas *c, struct canvas_rect cell, int32_t inset, canvas_color body, canvas_color rim) {
    struct canvas_rect box = shrunk(cell, inset), shadow = box, shine;
    int32_t edge = larger(1, box.w / 14);
    shadow.y += larger(1, box.w / 16);
    shine = (struct canvas_rect){box.x + box.w / 5, box.y + edge + 1, box.w - 2 * (box.w / 5), box.h / 3};
    circle(c, shadow, canvas_rgba(0, 0, 0, 70));
    circle(c, box, rim);
    circle(c, shrunk(box, edge), body);
    circle(c, shine, canvas_rgba(255, 255, 255, 56));
}

void gamekit_dot(struct canvas *c, struct canvas_rect cell, int32_t size, canvas_color color) {
    circle(c, (struct canvas_rect){cell.x + (cell.w - size) / 2, cell.y + (cell.h - size) / 2, size, size}, color);
}

void gamekit_status(struct canvas *c, const struct canvas_font *font, struct canvas_rect strip, const char *left,
                    const char *right) {
    int32_t baseline = strip.y + strip.h / 2 + 5;
    canvas_round_rect(c, strip, 9, look_field(150));
    if (font == NULL) {
        return;
    }
    (void)canvas_text(c, font, strip.x + STATUS_SIDE, baseline, STATUS_PX, left, look_ink());
    (void)canvas_text(c, font, strip.x + strip.w - STATUS_SIDE - canvas_text_width(font, STATUS_PX, right), baseline,
                      STATUS_PX, right, look_grey());
}

/* ── the random source ────────────────────────────────────────────────── */

void gamekit_random_seed(struct gamekit_random *r, uint64_t seed) {
    r->state = seed;
}

void gamekit_random_from_system(struct gamekit_random *r) {
    struct timespec now = {0, 0};
    uint64_t seed = 0;
    if (getrandom(&seed, sizeof seed, GRND_NONBLOCK) != (ssize_t)sizeof seed) {
        (void)clock_gettime(CLOCK_REALTIME, &now);
        seed = (uint64_t)now.tv_sec * 1000000007u + (uint64_t)now.tv_nsec;
    }
    gamekit_random_seed(r, seed);
}

/* The next 64 bits (the SplitMix64 step). */
static uint64_t next_bits(struct gamekit_random *r) {
    uint64_t z = (r->state += 0x9e3779b97f4a7c15u);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return z ^ (z >> 31);
}

uint32_t gamekit_random_below(struct gamekit_random *r, uint32_t below) {
    return (uint32_t)(((next_bits(r) >> 32) * below) >> 32);
}

uint32_t gamekit_pick_best(const int32_t *score, uint32_t count, struct gamekit_random *r) {
    uint32_t best = 0, equals = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (i == 0 || score[i] > score[best]) {
            best = i, equals = 1;
        } else if (score[i] == score[best] && gamekit_random_below(r, ++equals) == 0) {
            best = i; /* each of the equals with the same chance */
        }
    }
    return best;
}

/* ── the computer player's search ─────────────────────────────────────── */

/* `made` more positions made; false, and the look is cut short, when that
 * would be more than the limit allows. */
static bool spend_nodes(struct gamekit_search *s, uint32_t made) {
    if (made > s->node_limit - s->nodes) {
        s->cut_short = true;
        return false;
    }
    s->nodes += made;
    return true;
}

/* The successors of `position` made and paid for; none when the limit does not allow them. */
static uint32_t make_successors(struct gamekit_search *s, const void *position, struct gamekit_position *kid) {
    uint32_t kids = s->rules->successors(position, kid);
    return spend_nodes(s, kids) ? kids : 0;
}

/* What `position` is worth to the searching side looking `depth` more moves
 * ahead: the best of its successors when that side moves, the worst when
 * the other does, and no successor looked at that cannot change the answer
 * (alpha-beta). Meaningless once the look was cut short. */
static int32_t worth_ahead(struct gamekit_search *s, const void *position, int32_t depth, int32_t alpha, int32_t beta) {
    struct gamekit_position kid[GAMEKIT_BRANCHES];
    bool mine = s->rules->to_move(position) == s->side;
    int32_t best = mine ? -GAMEKIT_WORTH_MOST - 1 : GAMEKIT_WORTH_MOST + 1;
    uint32_t kids = depth > 0 ? make_successors(s, position, kid) : 0;
    if (s->cut_short) {
        return 0;
    }
    if (kids == 0) {
        return s->rules->worth(position, s->side, depth > 0);
    }
    for (uint32_t i = 0; i < kids && alpha < beta && !s->cut_short; i++) {
        int32_t worth = worth_ahead(s, &kid[i], depth - 1, alpha, beta);
        best = mine ? larger(best, worth) : smaller(best, worth);
        alpha = mine ? larger(alpha, best) : alpha;
        beta = mine ? beta : smaller(beta, best);
    }
    return best;
}

/* One look `depth` moves deep: the best successor into `*best`. False, and
 * `*best` untouched, when the limit cut it short. */
static bool look_ahead(struct gamekit_search *s, const void *position, int32_t depth, uint32_t *best) {
    struct gamekit_position kid[GAMEKIT_BRANCHES];
    uint32_t kids = make_successors(s, position, kid), found = 0;
    int32_t alpha = -GAMEKIT_WORTH_MOST - 1;
    for (uint32_t i = 0; i < kids && !s->cut_short; i++) {
        int32_t worth = worth_ahead(s, &kid[i], depth - 1, alpha, GAMEKIT_WORTH_MOST + 1);
        if (!s->cut_short && worth > alpha) {
            alpha = worth, found = i;
        }
    }
    if (s->cut_short) {
        return false;
    }
    *best = found;
    return true;
}

uint32_t gamekit_search_best(struct gamekit_search *s, const void *position, int32_t deepest) {
    uint32_t best = 0;
    s->nodes = 0, s->depth = 0, s->cut_short = false;
    s->side = s->rules->to_move(position);
    for (int32_t depth = 1; depth <= deepest && look_ahead(s, position, depth, &best); depth++) {
        s->depth = depth;
    }
    return best;
}
