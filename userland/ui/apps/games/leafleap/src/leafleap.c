#include "leafleap.h"

#include <stddef.h>
#include <string.h>

#define PX(n) LEAFLEAP_PX(n)
#define RUN_PUSH (PX(3) / 2)   /* a step's gain of speed on a leaf */
#define AIR_PUSH PX(1)         /* and in the air */
#define GAP_FIRST PX(62)       /* from the meadow to the first leaf, and between the low ones */
#define GAP_GROWS PX(34)       /* more than that, at the hardest */
#define GAP_CHANCE PX(12)      /* and up to this much by chance */
#define HALF_FIRST PX(74)
#define HALF_SHRINKS PX(38)
#define HARDEST 120u           /* the leaf from which it gets no harder */
#define REACH PX(150)          /* a leaf's middle is no further than this from the one below */
#define EDGE PX(8)             /* a leaf keeps this far from the view's sides */
#define VIEW_LEAD (LEAFLEAP_HEIGHT * 45 / 100) /* Kip is kept no higher than this in the view */
#define GROWN_AHEAD PX(160)    /* leaves are grown to this far above the view */
#define FALL_MARGIN PX(40)     /* Kip this far under the view: the climb is over */
#define STALL_US 250000        /* a longer wait between two frames counts as this */
#define BUD_FROM 8u
#define SWAYING_FROM 12u
#define DRY_FROM 30u

static int32_t clamp(int32_t value, int32_t low, int32_t high) {
    return value < low ? low : (value > high ? high : value);
}

static uint32_t at_most(uint32_t value, uint32_t most) {
    return value < most ? value : most;
}

/* `value` moved toward `aim` by no more than `step`. */
static int32_t toward(int32_t value, int32_t aim, int32_t step) {
    return value < aim ? clamp(value + step, value, aim) : clamp(value - step, aim, value);
}

int32_t leafleap_gap_at(uint32_t number) {
    return GAP_FIRST + (int32_t)at_most(number, HARDEST) * GAP_GROWS / (int32_t)HARDEST;
}

int32_t leafleap_half_at(uint32_t number) {
    return HALF_FIRST - (int32_t)at_most(number, HARDEST) * HALF_SHRINKS / (int32_t)HARDEST;
}

int32_t leafleap_mist_at(uint32_t reached) {
    if (reached < LEAFLEAP_MIST_FROM) {
        return 0;
    }
    return PX(1) / 4 + (int32_t)at_most(reached - LEAFLEAP_MIST_FROM, 100) * PX(1) / 100;
}

static struct leafleap_leaf *leaf_at(struct leafleap *g, uint32_t number) {
    return &g->leaf[number % LEAFLEAP_LEAVES];
}

const struct leafleap_leaf *leafleap_leaf_numbered(const struct leafleap *g, uint32_t number) {
    const struct leafleap_leaf *leaf = &g->leaf[number % LEAFLEAP_LEAVES];
    return number != 0 && leaf->number == number ? leaf : NULL;
}

/* What a new leaf is: plain low down; higher up more of them sway or are dry, and now and then one is a bud. */
static enum leafleap_kind kind_for(struct dice *dice, uint32_t number) {
    uint32_t thrown = dice_below(dice, 1000);
    uint32_t bud = number >= BUD_FROM ? 80u : 0u;
    uint32_t swaying = number >= SWAYING_FROM ? at_most(60u + (number - SWAYING_FROM) * 3u, 300u) : 0u;
    uint32_t dry = number >= DRY_FROM ? at_most(50u + (number - DRY_FROM) * 2u, 220u) : 0u;
    if (thrown < bud) {
        return LEAFLEAP_BUD;
    }
    if (thrown < bud + swaying) {
        return LEAFLEAP_SWAYING;
    }
    return thrown < bud + swaying + dry ? LEAFLEAP_DRY : LEAFLEAP_PLAIN;
}

/* The next leaf up: above the highest by the gap its number asks, within reach of it sideways, inside the view. */
static void grow_a_leaf(struct leafleap *g) {
    const struct leafleap_leaf *below = leafleap_leaf_numbered(g, g->highest);
    uint32_t number = g->highest + 1u;
    struct leafleap_leaf *leaf = leaf_at(g, number);
    int32_t from_x = below != NULL ? below->home : LEAFLEAP_WIDTH / 2, from_h = below != NULL ? below->h : 0;
    int32_t half = leafleap_half_at(number) + dice_between(&g->dice, 0, PX(8));
    int32_t room = half + EDGE;
    *leaf = (struct leafleap_leaf){.number = number, .kind = kind_for(&g->dice, number), .half = half};
    if (leaf->kind == LEAFLEAP_SWAYING) {
        room += LEAFLEAP_SWAY;
    }
    leaf->home = clamp(from_x + dice_between(&g->dice, -REACH, REACH), room, LEAFLEAP_WIDTH - room);
    leaf->x = leaf->home;
    leaf->h = from_h + leafleap_gap_at(number) + dice_between(&g->dice, 0, GAP_CHANCE);
    g->highest = number;
}

/* Leaves grown until they stand well above the view. */
static void grow(struct leafleap *g) {
    while (g->highest == 0 || leaf_at(g, g->highest)->h < g->foot + LEAFLEAP_HEIGHT + GROWN_AHEAD) {
        grow_a_leaf(g);
    }
}

void leafleap_new(struct leafleap *g, uint64_t seed) {
    memset(g, 0, sizeof *g);
    dice_seed(&g->dice, seed);
    g->x = LEAFLEAP_WIDTH / 2;
    g->facing = 1;
    g->foot = -LEAFLEAP_MEADOW;
    grow(g);
}

void leafleap_pause(struct leafleap *g, bool paused) {
    g->paused = paused;
}

/* Where a swaying leaf is on its way at a step: from one side to the other and back, evenly. */
static int32_t sway_at(uint32_t ticks, uint32_t number) {
    uint32_t half = LEAFLEAP_SWAY_STEPS / 2u, phase = (ticks + number * 37u) % LEAFLEAP_SWAY_STEPS;
    uint32_t along = phase < half ? phase : LEAFLEAP_SWAY_STEPS - phase;
    return (int32_t)along * 2 * LEAFLEAP_SWAY / (int32_t)half - LEAFLEAP_SWAY;
}

/* The swaying leaves moved a step on; the one Kip stands on carries Kip. */
static void sway_the_leaves(struct leafleap *g) {
    for (uint32_t i = 0; i < LEAFLEAP_LEAVES; i++) {
        struct leafleap_leaf *leaf = &g->leaf[i];
        int32_t to;
        if (leaf->number == 0 || leaf->kind != LEAFLEAP_SWAYING) {
            continue;
        }
        to = leaf->home + sway_at(g->ticks, leaf->number);
        if (g->standing == (int32_t)leaf->number) {
            g->x += to - leaf->x;
        }
        leaf->x = to;
    }
}

/* What the player asks, taken in: the run gathers toward the lean (half as fast in a crouch), and a jump is wished for a while. */
static void take_the_input(struct leafleap *g, const struct leafleap_input *in) {
    int32_t lean = clamp(in->lean, -LEAFLEAP_FULL, LEAFLEAP_FULL);
    bool on_a_leaf = g->standing >= 0;
    g->crouch = in->crouch && on_a_leaf;
    g->vx = toward(g->vx, lean * LEAFLEAP_SPEED_MOST / LEAFLEAP_FULL / (g->crouch ? 2 : 1), on_a_leaf ? RUN_PUSH : AIR_PUSH);
    g->facing = lean == 0 ? g->facing : (lean < 0 ? -1 : 1);
    if (in->jump) {
        g->wish_steps = LEAFLEAP_WISH_STEPS;
        g->wish_spring = clamp(in->spring, 0, LEAFLEAP_FULL);
    } else if (g->wish_steps != 0) {
        g->wish_steps--;
    }
}

static void leave_the_leaf(struct leafleap *g, int32_t upward, bool leapt) {
    g->standing = -1;
    g->off_steps = 0;
    g->vh = upward;
    g->leapt = leapt;
}

/* A wished jump made when Kip can make it: standing, or just stepped off a leaf. */
static void hop_if_wished(struct leafleap *g) {
    bool can = g->standing >= 0 || (!g->leapt && g->off_steps <= LEAFLEAP_GRACE_STEPS);
    if (g->wish_steps == 0 || !can) {
        return;
    }
    leave_the_leaf(g, LEAFLEAP_HOP + (LEAFLEAP_HOP_MOST - LEAFLEAP_HOP) * g->wish_spring / LEAFLEAP_FULL, true);
    g->wish_steps = 0;
}

/* Whether a leaf holds Kip at x. */
static bool holds(const struct leafleap_leaf *leaf, int32_t x) {
    int32_t off = x - leaf->x;
    return leaf->fell == 0 && off >= -(leaf->half + LEAFLEAP_CATCH) && off <= leaf->half + LEAFLEAP_CATCH;
}

/* A step along the meadow or a leaf: Kip stays on it, or steps off its edge. */
static void run(struct leafleap *g) {
    const struct leafleap_leaf *leaf = leafleap_leaf_numbered(g, (uint32_t)g->standing);
    g->x = clamp(g->x + g->vx, LEAFLEAP_KIP_HALF, LEAFLEAP_WIDTH - LEAFLEAP_KIP_HALF);
    if (g->standing == 0) {
        return;
    }
    if (leaf == NULL || !holds(leaf, g->x)) {
        leave_the_leaf(g, 0, false);
    } else {
        g->h = leaf->h;
    }
}

/* The highest leaf whose top Kip's feet came down through in this step, from `from` to g->h; NULL when none. */
static struct leafleap_leaf *leaf_under(struct leafleap *g, int32_t from) {
    struct leafleap_leaf *best = NULL;
    for (uint32_t i = 0; i < LEAFLEAP_LEAVES; i++) {
        struct leafleap_leaf *leaf = &g->leaf[i];
        bool crossed = leaf->number != 0 && leaf->h <= from && leaf->h >= g->h;
        if (crossed && holds(leaf, g->x) && (best == NULL || leaf->h > best->h)) {
            best = leaf;
        }
    }
    return best;
}

/* Kip comes down on a leaf: stands, and a bud tosses Kip up again at once. */
static void land_on(struct leafleap *g, const struct leafleap_leaf *leaf) {
    g->h = leaf->h;
    g->standing = (int32_t)leaf->number;
    g->vh = 0;
    g->leapt = false;
    g->reached = leaf->number > g->reached ? leaf->number : g->reached;
    if (leaf->kind == LEAFLEAP_BUD) {
        leave_the_leaf(g, LEAFLEAP_TOSS, true);
        g->tossed = g->ticks;
    }
}

/* A step through the air: up or down, and onto a leaf or the meadow when the feet come down on one. */
static void fly(struct leafleap *g) {
    int32_t from = g->h;
    const struct leafleap_leaf *leaf;
    g->off_steps++;
    g->vh = clamp(g->vh - LEAFLEAP_GRAVITY, -LEAFLEAP_FALL_MOST, LEAFLEAP_TOSS);
    g->x = clamp(g->x + g->vx, LEAFLEAP_KIP_HALF, LEAFLEAP_WIDTH - LEAFLEAP_KIP_HALF);
    g->h += g->vh;
    leaf = g->vh < 0 ? leaf_under(g, from) : NULL;
    if (leaf != NULL) {
        land_on(g, leaf);
    } else if (g->h <= 0) {
        g->h = 0;
        g->standing = 0;
        g->vh = 0;
        g->leapt = false;
    }
}

/* The dry leaf Kip stands on wilts, and drops when it has held long enough: Kip falls with the next step. */
static void wilt(struct leafleap *g) {
    struct leafleap_leaf *leaf = g->standing > 0 ? leaf_at(g, (uint32_t)g->standing) : NULL;
    if (leaf == NULL || leaf->kind != LEAFLEAP_DRY) {
        return;
    }
    leaf->stood++;
    if (leaf->stood >= LEAFLEAP_WILT_STEPS) {
        leaf->fell = g->ticks;
    }
}

/* The view goes up after Kip, a sixth of the way a step, and with the mist; never down. */
static void follow(struct leafleap *g) {
    int32_t aim = g->h - VIEW_LEAD;
    if (aim > g->foot) {
        g->foot += (aim - g->foot) / 6 + 1;
    }
    g->foot += leafleap_mist_at(g->reached);
}

void leafleap_step(struct leafleap *g, const struct leafleap_input *in) {
    if (g->paused) {
        return;
    }
    if (g->over) {
        g->over_steps++;
        return;
    }
    g->ticks++;
    sway_the_leaves(g);
    take_the_input(g, in);
    hop_if_wished(g);
    if (g->standing >= 0) {
        run(g);
    } else {
        fly(g);
    }
    wilt(g);
    follow(g);
    grow(g);
    g->over = g->h < g->foot - FALL_MARGIN;
}

uint32_t leafleap_steps_due(int64_t *owed_us, int64_t elapsed_us) {
    uint32_t steps = 0;
    *owed_us += clamp((int32_t)(elapsed_us < STALL_US ? elapsed_us : STALL_US), 0, STALL_US);
    while (*owed_us >= LEAFLEAP_STEP_US && steps < LEAFLEAP_STEPS_MOST) {
        *owed_us -= LEAFLEAP_STEP_US;
        steps++;
    }
    if (*owed_us >= LEAFLEAP_STEP_US) {
        *owed_us = 0;
    }
    return steps;
}
