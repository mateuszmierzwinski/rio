#include "motion.h"

#include <string.h>

#define Q 256                /* positions are kept in 256ths of a sample */
#define WARM_FULL (MOTION_TRAIL_MS / 4)
#define WARM_FRESH (WARM_FULL - MOTION_FRESH_MS / 4)
#define STIR_LEAST 8         /* levels a sample changes by in one picture to count as moving, with a quiet camera */
#define STIR_MOST 48
#define STIR_NOISES 4        /* and with a noisy one: this many times a sample's usual change from picture to picture */
#define CELL_STIR_LEAST 4    /* samples that changed in a square for something to have moved there: noise changes one here, one there */
#define CELL_MATCH_LEAST 8   /* and for the square to be looked for in the picture before */
#define REACH_X 6            /* samples a square is looked for to either side */
#define REACH_Y 8            /* and up and down: a jump is quicker than a step */
#define STEP_COST 12u        /* what a sample of movement costs a match: of two equal ones the shorter is taken */
#define LIGHT_MOST 96        /* levels the light is followed by, from one picture to the next */
#define FLOOD (MOTION_CELLS * 6 / 10) /* more squares than this changed: the scene itself did (a light, the camera turned) */
#define COLUMN_LEAST 2       /* fresh samples that make a column part of a body */
#define BODY_LEAST 60u       /* fresh samples that make a body: less is a speck */
#define BODY_TALL_LEAST 24   /* rows a body is tall at the least: less is a pet, a curtain's hem */
#define BODY_GAP 10          /* columns a body may be broken by */
#define FLOW_LEAST 2         /* squares with a vector before the body is said to move */
#define LEAN_FULL (MOTION_W / 4) /* the middle this many columns from the picture's is a full lean */
#define LEAN_AHEAD_MS 150    /* the lean is where the body will be this much later */
#define STEP_SPEED 45        /* samples a second sideways that are a step and not a sway */
#define LEAN_DEAD 150        /* thousandths of a full lean that are no lean: a child who stands, stands */
#define JUMP_SPEED 60        /* samples a second upward that may be a jump */
#define JUMP_RISE (5 * Q)    /* and this far up at that speed is one */
#define JUMP_SPRING_SPAN 120 /* samples a second over JUMP_SPEED that make the biggest jump */
#define CROUCH_DEPTH (12 * Q)
#define HEIGHT_MOST (40 * Q)
#define CROUCH_LATELY_MS 900 /* a jump this soon after a crouch springs from it */
#define LIVELY_FULL_CELLS 24 /* squares of the body moving in one picture that are as lively as it gets */
#define LONG_AGO_MS 60000

struct match {
    int32_t dx, dy;
    uint32_t cost;
};

struct run {
    int32_t left, right; /* columns */
    uint32_t mass;       /* fresh samples in them */
};

struct flow {
    int32_t x, y;         /* the vectors of the body's squares, added up */
    int32_t across, down; /* how many squares had a vector, and one with a part up or down */
};

static int32_t size_of(int32_t value) {
    return value < 0 ? -value : value;
}

static int32_t clamp(int32_t value, int32_t low, int32_t high) {
    return value < low ? low : (value > high ? high : value);
}

void motion_begin(struct motion *m) {
    memset(m, 0, sizeof *m);
    m->stir = STIR_LEAST;
    m->since_crouch_ms = LONG_AGO_MS;
    m->since_jump_ms = LONG_AGO_MS;
}

static uint32_t cell_of(uint32_t i) {
    return i / MOTION_W / MOTION_CELL * MOTION_CELLS_ACROSS + i % MOTION_W / MOTION_CELL;
}

/* How much brighter the picture is than the one before where nothing moved: the light's, or the camera's
 * exposure. The middle one of all the samples' changes, so that somebody who steps in does not count. */
static int32_t light_step(const struct motion *m, const uint8_t *luma) {
    uint32_t counts[2 * LIGHT_MOST + 1] = {0}, below = 0;
    int32_t step = -LIGHT_MOST;
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        counts[clamp((int32_t)luma[i] - (int32_t)m->before[i], -LIGHT_MOST, LIGHT_MOST) + LIGHT_MOST]++;
    }
    while (step < LIGHT_MOST && below + counts[step + LIGHT_MOST] <= MOTION_PIXELS / 2) {
        below += counts[step + LIGHT_MOST];
        step++;
    }
    return step;
}

/* The samples that changed, counted in each square; and from the ones that did not, the camera's noise,
 * which sets how big a change counts from the next picture on. */
static void count_the_stir(struct motion *m, const uint8_t *luma, int32_t light) {
    int32_t quiet_sum = 0, quiet = 0;
    memset(m->cell_stir, 0, sizeof m->cell_stir);
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        int32_t change = size_of((int32_t)luma[i] - (int32_t)m->before[i] - light);
        if (change > m->stir) {
            m->cell_stir[cell_of(i)]++;
        } else {
            quiet_sum += change;
            quiet++;
        }
    }
    if (quiet != 0) {
        m->noise += (quiet_sum * Q / quiet - m->noise) / 8;
    }
    m->stir = clamp(STIR_NOISES * m->noise / Q + 2, STIR_LEAST, STIR_MOST);
}

/* The squares something moved in; a picture that changed nearly whole is taken as one in which nothing did. */
static void count_the_moving_squares(struct motion *m) {
    m->moving_cells = 0;
    for (uint32_t cell = 0; cell < MOTION_CELLS; cell++) {
        m->moving_cells += m->cell_stir[cell] >= CELL_STIR_LEAST ? 1u : 0u;
    }
    if (m->moving_cells > FLOOD) {
        memset(m->cell_stir, 0, sizeof m->cell_stir);
        m->moving_cells = 0;
    }
}

/* Every sample is remembered as changed for that much less: after MOTION_TRAIL_MS, not at all. */
static void cool(struct motion *m) {
    uint8_t step = (uint8_t)clamp(m->gap_ms / 4, 1, WARM_FULL);
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        m->warm[i] = m->warm[i] > step ? (uint8_t)(m->warm[i] - step) : 0;
    }
}

/* The samples of one moving square that changed are warm again. */
static void warm_a_square(struct motion *m, const uint8_t *luma, int32_t light, uint32_t cell) {
    uint32_t corner = cell / MOTION_CELLS_ACROSS * MOTION_CELL * MOTION_W + cell % MOTION_CELLS_ACROSS * MOTION_CELL;
    for (uint32_t row = 0; row < MOTION_CELL; row++) {
        for (uint32_t i = corner + row * MOTION_W; i < corner + row * MOTION_W + MOTION_CELL; i++) {
            if (size_of((int32_t)luma[i] - (int32_t)m->before[i] - light) > m->stir) {
                m->warm[i] = WARM_FULL;
            }
        }
    }
}

/* How unlike two squares are: the sum of their samples' differences, given up once it is past `most`. */
static uint32_t square_cost(const uint8_t *now, const uint8_t *was, uint32_t most) {
    uint32_t cost = 0;
    for (uint32_t row = 0; row < MOTION_CELL && cost <= most; row++) {
        for (uint32_t x = 0; x < MOTION_CELL; x++) {
            cost += (uint32_t)size_of((int32_t)now[row * MOTION_W + x] - (int32_t)was[row * MOTION_W + x]);
        }
    }
    return cost;
}

/* The square at (x, y) looked for in the picture before, `dy` rows up from here and to either side. */
static void try_a_row(const struct motion *m, const uint8_t *luma, int32_t x, int32_t y, int32_t dy, struct match *best) {
    for (int32_t dx = -REACH_X; dx <= REACH_X; dx++) {
        uint32_t cost = STEP_COST * (uint32_t)(size_of(dx) + size_of(dy));
        if (x - dx < 0 || x - dx + MOTION_CELL > MOTION_W || cost >= best->cost) {
            continue;
        }
        cost += square_cost(luma + y * MOTION_W + x, m->before + (y - dy) * MOTION_W + (x - dx), best->cost - cost);
        if (cost < best->cost) {
            *best = (struct match){dx, dy, cost};
        }
    }
}

/* Where a square came from: the vector that brings the picture before onto it best, nought when none is clearly
 * better than its not having moved (something new came into sight, or went). */
static struct match match_a_square(const struct motion *m, const uint8_t *luma, uint32_t cell) {
    int32_t x = (int32_t)(cell % MOTION_CELLS_ACROSS) * MOTION_CELL, y = (int32_t)(cell / MOTION_CELLS_ACROSS) * MOTION_CELL;
    uint32_t still = square_cost(luma + y * MOTION_W + x, m->before + y * MOTION_W + x, UINT32_MAX - 1u);
    struct match best = {0, 0, still};
    for (int32_t dy = -REACH_Y; dy <= REACH_Y; dy++) {
        if (y - dy >= 0 && y - dy + MOTION_CELL <= MOTION_H) {
            try_a_row(m, luma, x, y, dy, &best);
        }
    }
    return best.cost * 2u > still ? (struct match){0, 0, still} : best;
}

/* Each moving square's samples warmed and its vector found; no vectors across a long wait between pictures. */
static void follow_the_squares(struct motion *m, const uint8_t *luma, int32_t light) {
    bool matching = m->gap_ms < MOTION_GAP_MOST_MS;
    for (uint32_t cell = 0; cell < MOTION_CELLS; cell++) {
        struct match found = {0, 0, 0};
        if (m->cell_stir[cell] >= CELL_STIR_LEAST) {
            warm_a_square(m, luma, light, cell);
        }
        if (matching && m->cell_stir[cell] >= CELL_MATCH_LEAST) {
            found = match_a_square(m, luma, cell);
        }
        m->vx[cell] = (int8_t)found.dx;
        m->vy[cell] = (int8_t)found.dy;
    }
}

/* The last second's vectors of each square, added up: what was added a second ago has faded out. */
static void trail_the_vectors(struct motion *m) {
    int32_t keep = 1024 - m->gap_ms * 1024 / MOTION_TRAIL_MS;
    for (uint32_t cell = 0; cell < MOTION_CELLS; cell++) {
        m->trail_x[cell] = (int16_t)clamp(m->trail_x[cell] * keep / 1024 + m->vx[cell] * 16, INT16_MIN, INT16_MAX);
        m->trail_y[cell] = (int16_t)clamp(m->trail_y[cell] * keep / 1024 + m->vy[cell] * 16, INT16_MIN, INT16_MAX);
    }
}

/* This picture against the one before: what changed, where it moved from, and the second's memory of both. */
static void compare(struct motion *m, const uint8_t *luma) {
    int32_t light = light_step(m, luma);
    count_the_stir(m, luma, light);
    count_the_moving_squares(m);
    cool(m);
    follow_the_squares(m, luma, light);
    trail_the_vectors(m);
}

static void count_the_columns(struct motion *m) {
    memset(m->column, 0, sizeof m->column);
    for (int32_t i = 0; i < MOTION_PIXELS; i++) {
        m->column[i % MOTION_W] += m->warm[i] >= WARM_FRESH ? 1u : 0u;
    }
}

/* Whether a run of columns is the one the player was last seen in. */
static bool holds_the_player(const struct motion *m, const struct run *run) {
    int32_t x = m->x / Q;
    return m->tracked && run->mass >= BODY_LEAST && x >= run->left - BODY_GAP && x <= run->right + BODY_GAP;
}

/* The better of two runs of columns for the body: the one the player was in, or else the one with more in it. */
static struct run better_of(const struct motion *m, struct run best, struct run run) {
    if (holds_the_player(m, &best)) {
        return best;
    }
    return holds_the_player(m, &run) || run.mass > best.mass ? run : best;
}

/* The columns the body is in: what moved lately falls into runs of columns, broken where more than BODY_GAP
 * columns next to one another are empty, and one of them is the player. */
static struct run find_the_run(const struct motion *m) {
    struct run best = {0}, run = {0};
    int32_t gap = BODY_GAP + 1;
    for (int32_t x = 0; x < MOTION_W; x++) {
        if (m->column[x] < COLUMN_LEAST) {
            gap++;
            continue;
        }
        if (gap > BODY_GAP) {
            best = better_of(m, best, run);
            run = (struct run){.left = x};
        }
        run.right = x;
        run.mass += m->column[x];
        gap = 0;
    }
    return better_of(m, best, run);
}

/* What of a run's columns is as warm as `warm`, as a box with its mass: a mass of 0 when that is no body. */
static struct motion_body measure(const struct motion *m, const struct run *run, uint8_t warm) {
    struct motion_body body = {.left = MOTION_W, .right = -1, .top = MOTION_H, .foot = -1};
    for (int32_t y = 0; y < MOTION_H; y++) {
        for (int32_t x = run->left; x <= run->right; x++) {
            if (m->warm[y * MOTION_W + x] >= warm) {
                body.mass++;
                body.left = x < body.left ? x : body.left;
                body.right = x > body.right ? x : body.right;
                body.top = y < body.top ? y : body.top;
                body.foot = y;
            }
        }
    }
    return body.mass >= BODY_LEAST && body.foot - body.top + 1 >= BODY_TALL_LEAST ? body : (struct motion_body){0};
}

/* The squares of the body's box that moved in this picture. */
static uint32_t stir_in(const struct motion *m, const struct motion_body *body) {
    uint32_t stir = 0;
    for (int32_t down = body->top / MOTION_CELL; down <= body->foot / MOTION_CELL; down++) {
        for (int32_t across = body->left / MOTION_CELL; across <= body->right / MOTION_CELL; across++) {
            stir += m->cell_stir[down * MOTION_CELLS_ACROSS + across] >= CELL_STIR_LEAST ? 1u : 0u;
        }
    }
    return stir;
}

/* The body: the run of columns the player is in, and in it what moved in this very picture, which is where
 * they are now; when too little did, what moved within MOTION_FRESH_MS. A mass of 0 for none. */
static struct motion_body find_the_body(struct motion *m) {
    struct motion_body body;
    struct run run;
    count_the_columns(m);
    run = find_the_run(m);
    if (run.mass < BODY_LEAST) {
        return (struct motion_body){0};
    }
    body = measure(m, &run, WARM_FULL);
    if (body.mass == 0) {
        body = measure(m, &run, WARM_FRESH);
    }
    if (body.mass != 0) {
        body.stir = stir_in(m, &body);
    }
    return body;
}

/* Nobody is there: everything about the player is forgotten but the count of jumps. */
static void forget_the_player(struct motion *m) {
    m->tracked = false;
    m->jumped = false;
    m->seen_ms = 0;
    m->height = 0;
    m->height_ms = 0;
    m->rise = 0;
    m->rise_ms = 0;
    m->lean = 0;
    m->lively = 0;
}

/* The vectors of the squares in the body's box, added up. */
static struct flow flow_of(const struct motion *m, const struct motion_body *body) {
    struct flow flow = {0};
    for (int32_t down = body->top / MOTION_CELL; down <= body->foot / MOTION_CELL; down++) {
        for (int32_t across = body->left / MOTION_CELL; across <= body->right / MOTION_CELL; across++) {
            int32_t cell = down * MOTION_CELLS_ACROSS + across;
            flow.x += m->vx[cell];
            flow.y += m->vy[cell];
            flow.across += m->vx[cell] != 0 || m->vy[cell] != 0 ? 1 : 0;
            flow.down += m->vy[cell] != 0 ? 1 : 0;
        }
    }
    return flow;
}

/* The body's speed from its squares' vectors: samples a second to the camera's right, and up. */
static void read_the_speed(struct motion *m, const struct motion_body *body) {
    struct flow flow = flow_of(m, body);
    m->sideways = flow.across >= FLOW_LEAST ? flow.x * 1000 / (flow.across * m->gap_ms) : 0;
    m->upward = flow.down >= FLOW_LEAST ? -flow.y * 1000 / (flow.across * m->gap_ms) : 0;
}

/* The body of this picture followed: its middle and top smoothed, and how long it has been seen. None found:
 * it is held where it was, with no speed, and after MOTION_GONE_MS nobody is there. */
static void follow_the_body(struct motion *m, const struct motion_body *body) {
    int32_t middle = (body->left + body->right + 1) * Q / 2, top = body->top * Q;
    if (body->mass == 0) {
        m->sideways = 0;
        m->upward = 0;
        m->unseen_ms += m->gap_ms;
        if (m->tracked && m->unseen_ms >= MOTION_GONE_MS - MOTION_FRESH_MS) {
            forget_the_player(m);
        }
        return;
    }
    m->x = m->tracked ? m->x + (middle - m->x) / 4 : middle;
    m->top = m->tracked ? m->top + (top - m->top) / 4 : top;
    m->seen_ms = m->tracked ? clamp(m->seen_ms + m->gap_ms, 0, LONG_AGO_MS) : 0;
    m->tracked = true;
    m->unseen_ms = 0;
    m->body = *body;
    read_the_speed(m, body);
}

/* The lean: the middle against the picture's, pushed on by the speed sideways; mirrored, and nought in the dead zone. */
static void read_the_lean(struct motion *m) {
    int32_t from_middle = (m->x - MOTION_W * Q / 2) * 1000 / (LEAN_FULL * Q);
    int32_t ahead = size_of(m->sideways) >= STEP_SPEED ? m->sideways * LEAN_AHEAD_MS / LEAN_FULL : 0;
    int32_t lean = clamp(-(from_middle + ahead), -1000, 1000);
    m->lean = size_of(lean) < LEAN_DEAD ? 0 : lean;
}

/* A run upward that was long and quick enough: one jump, bigger the quicker it is and from a crouch. */
static void count_a_jump(struct motion *m) {
    int32_t speed = m->rise * 1000 / (m->rise_ms * Q);
    int32_t spring = (speed - JUMP_SPEED) * 1000 / JUMP_SPRING_SPAN + (m->since_crouch_ms <= CROUCH_LATELY_MS ? 500 : 0);
    m->moves.jumps++;
    m->moves.spring = (float)clamp(spring, 0, 1000) / 1000.0f;
    m->jumped = true;
    m->since_jump_ms = 0;
}

/* The jump: the body's vectors going up quickly for long enough; one run upward is one jump. */
static void read_the_jump(struct motion *m, int32_t step) {
    m->since_jump_ms = clamp(m->since_jump_ms + m->gap_ms, 0, LONG_AGO_MS);
    if (m->upward < JUMP_SPEED) {
        m->rise = 0;
        m->rise_ms = 0;
        m->jumped = m->jumped && m->upward > 0;
        return;
    }
    m->rise += step;
    m->rise_ms += m->gap_ms;
    if (!m->jumped && m->rise >= JUMP_RISE && m->seen_ms >= MOTION_READY_MS) {
        count_a_jump(m);
    }
}

/* How far the body has gone up or down, from its vectors; down by CROUCH_DEPTH is a crouch. A height that
 * stays away from nought longer than MOTION_CROUCH_MOST_MS is taken for where the player stands now. */
static void read_the_height(struct motion *m) {
    int32_t step = m->upward * m->gap_ms * Q / 1000;
    bool crouch;
    m->height = clamp(m->height + step, -HEIGHT_MOST, HEIGHT_MOST);
    m->height_ms = size_of(m->height) >= CROUCH_DEPTH ? m->height_ms + m->gap_ms : 0;
    if (m->height_ms > MOTION_CROUCH_MOST_MS) {
        m->height = 0;
        m->height_ms = 0;
    }
    crouch = m->height <= -CROUCH_DEPTH;
    m->since_crouch_ms = crouch ? 0 : clamp(m->since_crouch_ms + m->gap_ms, 0, LONG_AGO_MS);
    m->moves.crouch = crouch;
    read_the_jump(m, step);
}

static void read_the_liveliness(struct motion *m, const struct motion_body *body) {
    int32_t now = clamp((int32_t)body->stir * 1000 / LIVELY_FULL_CELLS, 0, 1000);
    m->lively += (now - m->lively) / 4;
}

/* What a game reads: nothing of the moves means anything before the player has been seen a while. */
static void say_the_moves(struct motion *m) {
    m->moves.room_known = true;
    m->moves.present = m->tracked;
    m->moves.ready = m->tracked && m->seen_ms >= MOTION_READY_MS;
    m->moves.lean = m->moves.ready ? (float)m->lean / 1000.0f : 0.0f;
    m->moves.crouch = m->moves.ready && m->moves.crouch;
    m->moves.lively = m->moves.ready ? (float)m->lively / 1000.0f : 0.0f;
    if (!m->tracked) {
        m->body = (struct motion_body){0};
    }
}

/* The outline: every sample that changed within MOTION_TRAIL_MS, as a mirror shows it. */
static void draw_the_outline(struct motion *m) {
    memset(m->outline, 0, sizeof m->outline);
    for (int32_t i = 0; i < MOTION_PIXELS; i++) {
        if (m->warm[i] != 0) {
            int32_t shown = i / MOTION_W * MOTION_W + (MOTION_W - 1 - i % MOTION_W);
            m->outline[shown / 8] |= (uint8_t)(1u << (shown % 8));
        }
    }
}

/* The moves of a picture that had one before it. */
static void judge(struct motion *m, const uint8_t *luma) {
    struct motion_body body;
    compare(m, luma);
    body = find_the_body(m);
    follow_the_body(m, &body);
    if (m->tracked) {
        read_the_lean(m);
        read_the_height(m);
        read_the_liveliness(m, &body);
    }
    say_the_moves(m);
    draw_the_outline(m);
}

bool motion_frame(struct motion *m, const uint8_t *luma, size_t bytes, int64_t at_ms) {
    if (m == NULL || luma == NULL || bytes != MOTION_PIXELS || (m->frames != 0 && at_ms < m->last_ms)) {
        return false;
    }
    if (m->frames != 0) {
        m->gap_ms = clamp((int32_t)(at_ms - m->last_ms > MOTION_GAP_MOST_MS ? MOTION_GAP_MOST_MS : at_ms - m->last_ms), 1,
                          MOTION_GAP_MOST_MS);
        judge(m, luma);
    }
    memcpy(m->before, luma, MOTION_PIXELS);
    m->last_ms = at_ms;
    m->frames++;
    return true;
}

bool motion_outline_at(const uint8_t *outline, int32_t x, int32_t y) {
    int32_t i = y * MOTION_W + x;
    return outline != NULL && x >= 0 && x < MOTION_W && y >= 0 && y < MOTION_H && (outline[i / 8] >> (i % 8) & 1u) != 0;
}

struct motion_vector motion_vector_at(const struct motion *m, int32_t across, int32_t down) {
    int32_t cell = down * MOTION_CELLS_ACROSS + (MOTION_CELLS_ACROSS - 1 - across);
    if (m == NULL || across < 0 || across >= MOTION_CELLS_ACROSS || down < 0 || down >= MOTION_CELLS_DOWN) {
        return (struct motion_vector){0, 0};
    }
    return (struct motion_vector){-m->trail_x[cell] / 16, m->trail_y[cell] / 16};
}

struct motion_body motion_body_seen(const struct motion *m) {
    return m != NULL ? m->body : (struct motion_body){0};
}
