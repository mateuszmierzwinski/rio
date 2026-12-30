#include "riskybirds.h"

#include <string.h>

#define LIFT 128        /* what steering adds to the climb a step: half a pixel */
#define SINK 16         /* what gliding loses */
#define DRAG_KEPT 7     /* of 8 parts of the climb kept a step */
#define PACE_START RISKYBIRDS_PX(4)
#define PACE_GAINED_MOST RISKYBIRDS_PX(5)
#define PACE_STEPS 8u   /* steps for the pace to gain 1/256 pixel */
#define GAP_START 60u
#define GAP_LEAST 18u
#define GAP_STEPS 300u  /* steps for the gap to lose one */
#define TALL_START 90
#define TALL_GAINED_MOST 80u
#define TALL_STEPS 100u /* steps for the tallest hazard to gain a pixel */
#define BOOST_UP 4
#define BOOST_DOWN 8
#define GUST_FASTER (RISKYBIRDS_PX(1) + 128) /* the wind outruns the air by a pixel and a half */
#define STALL_US 1000000 /* no more than a second is taken in at once */
#define REED_WIDTH RISKYBIRDS_PX(6)

/* ── the difficulty ────────────────────────────────────────────────────── */

static uint32_t at_most(uint32_t value, uint32_t most) {
    return value < most ? value : most;
}

int32_t riskybirds_pace(uint32_t ticks) {
    return PACE_START + (int32_t)at_most(ticks / PACE_STEPS, (uint32_t)PACE_GAINED_MOST);
}

uint32_t riskybirds_hazard_gap(uint32_t ticks) {
    return GAP_START - at_most(ticks / GAP_STEPS, GAP_START - GAP_LEAST);
}

int32_t riskybirds_tallest(uint32_t ticks) {
    return RISKYBIRDS_PX(TALL_START + (int32_t)at_most(ticks / TALL_STEPS, TALL_GAINED_MOST));
}

int32_t riskybirds_speed(const struct riskybirds *g) {
    return riskybirds_pace(g->ticks) + g->boost;
}

uint32_t riskybirds_gain(int32_t speed, uint32_t followers, bool skimming) {
    uint32_t pixels = speed > 0 ? (uint32_t)speed / 256u : 0;
    return pixels * (1u + at_most(followers, RISKYBIRDS_FLOCK_MOST)) * (skimming ? 2u : 1u);
}

/* ── what touches what ─────────────────────────────────────────────────── */

/* A swell's top at `x`: a triangle over its width. */
static int32_t wave_top_at(const struct riskybirds_thing *t, int32_t x) {
    int32_t half = t->width / 2, from_middle = x - (t->x + half);
    from_middle = from_middle < 0 ? -from_middle : from_middle;
    if (half <= 0 || from_middle >= half) {
        return RISKYBIRDS_WATER;
    }
    return RISKYBIRDS_WATER - (int32_t)((int64_t)t->height * (half - from_middle) / half);
}

int32_t riskybirds_top_at(const struct riskybirds_thing *t, int32_t x) {
    if (t->kind == RISKYBIRDS_WAVE) {
        return wave_top_at(t, x);
    }
    if (t->kind == RISKYBIRDS_REED && x >= t->x && x <= t->x + t->width) {
        return RISKYBIRDS_WATER - t->height;
    }
    return RISKYBIRDS_WATER;
}

bool riskybirds_hits(const struct riskybirds_thing *t, int32_t x, int32_t y) {
    int32_t top = riskybirds_top_at(t, x);
    return top < RISKYBIRDS_WATER && y + RISKYBIRDS_BODY >= top;
}

bool riskybirds_in_gust(const struct riskybirds_thing *t, int32_t x, int32_t y) {
    return t->kind == RISKYBIRDS_GUST && x >= t->x && x <= t->x + t->width && y >= t->y && y <= t->y + t->height;
}

struct riskybirds_point riskybirds_follower(const struct riskybirds *g, uint32_t index) {
    uint32_t back = index + 1u;
    int32_t stagger = (index & 1u) != 0 ? RISKYBIRDS_STAGGER : -RISKYBIRDS_STAGGER;
    int32_t path = g->trail[(g->ticks - back * RISKYBIRDS_DELAY) % RISKYBIRDS_TRAIL];
    return (struct riskybirds_point){RISKYBIRDS_LEADER_X - (int32_t)back * RISKYBIRDS_SPACING, path + stagger};
}

/* Whether a bird at (x, y) touches any swell or reed. */
static bool hits_anything(const struct riskybirds *g, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (riskybirds_hits(&g->thing[i], x, y)) {
            return true;
        }
    }
    return false;
}

/* ── the leader ────────────────────────────────────────────────────────── */

/* The push of every gust the leader is in. */
static int32_t wind_on_the_leader(const struct riskybirds *g) {
    int32_t push = 0;
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (riskybirds_in_gust(&g->thing[i], RISKYBIRDS_LEADER_X, g->y)) {
            push += g->thing[i].push;
        }
    }
    return push;
}

/* The leader's height a step on: steering or sinking, the wind, the air's drag, and the ceiling. Remembered in the trail. */
static void fly_the_leader(struct riskybirds *g, int32_t steer) {
    int32_t will = steer < 0 ? -LIFT : (steer > 0 ? LIFT : SINK);
    g->climb = (g->climb + will + wind_on_the_leader(g)) * DRAG_KEPT / 8;
    g->y += g->climb;
    if (g->y < RISKYBIRDS_CEILING) {
        g->y = RISKYBIRDS_CEILING;
        g->climb = 0;
    }
    g->trail[g->ticks % RISKYBIRDS_TRAIL] = g->y;
}

/* Skimming gathers speed up to RISKYBIRDS_BOOST_MOST; higher up it is lost again, twice as fast. */
static void gather_speed(struct riskybirds *g) {
    g->skimming = g->y >= RISKYBIRDS_SKIM;
    g->boost += g->skimming ? BOOST_UP : -BOOST_DOWN;
    g->boost = g->boost > RISKYBIRDS_BOOST_MOST ? RISKYBIRDS_BOOST_MOST : g->boost;
    g->boost = g->boost < 0 ? 0 : g->boost;
}

/* ── the things ────────────────────────────────────────────────────────── */

/* How far a thing of `kind` moves to the left in a step of the air's `speed`: wind faster, a stray slower. */
static int32_t drift_of(int32_t kind, int32_t speed) {
    switch (kind) {
    case RISKYBIRDS_GUST:
        return speed + GUST_FASTER;
    case RISKYBIRDS_STRAY:
        return speed * 3 / 4;
    default:
        return speed;
    }
}

/* Everything moved a step to the left; swells rise; what has left the field is gone. */
static void drift(struct riskybirds *g, int32_t speed) {
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        struct riskybirds_thing *t = &g->thing[i];
        if (t->kind == RISKYBIRDS_NOTHING) {
            continue;
        }
        t->x -= drift_of(t->kind, speed);
        if (t->kind == RISKYBIRDS_WAVE) {
            t->height = t->height + t->rise < t->peak ? t->height + t->rise : t->peak;
        }
        if (t->x + t->width < 0) {
            t->kind = RISKYBIRDS_NOTHING;
        }
    }
}

/* The thing put where there is room for one; with none, it does not come. */
static void put(struct riskybirds *g, struct riskybirds_thing thing) {
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (g->thing[i].kind == RISKYBIRDS_NOTHING) {
            g->thing[i] = thing;
            return;
        }
    }
}

/* A swell entering at the right: low now, rising at its own rate to a peak the player cannot see yet. */
static struct riskybirds_thing a_wave(struct riskybirds *g) {
    struct riskybirds_thing t = {.kind = RISKYBIRDS_WAVE, .x = RISKYBIRDS_WIDTH, .height = RISKYBIRDS_PX(6)};
    t.width = dice_between(&g->dice, RISKYBIRDS_PX(60), RISKYBIRDS_PX(120));
    t.peak = dice_between(&g->dice, RISKYBIRDS_PX(30), riskybirds_tallest(g->ticks));
    t.rise = dice_between(&g->dice, 64, 384);
    return t;
}

static struct riskybirds_thing a_reed(struct riskybirds *g) {
    struct riskybirds_thing t = {.kind = RISKYBIRDS_REED, .x = RISKYBIRDS_WIDTH, .width = REED_WIDTH};
    t.height = dice_between(&g->dice, RISKYBIRDS_PX(40), riskybirds_tallest(g->ticks));
    return t;
}

/* A band of wind somewhere above the skimming height, lifting or pressing down. */
static struct riskybirds_thing a_gust(struct riskybirds *g) {
    struct riskybirds_thing t = {.kind = RISKYBIRDS_GUST, .x = RISKYBIRDS_WIDTH};
    t.width = dice_between(&g->dice, RISKYBIRDS_PX(180), RISKYBIRDS_PX(320));
    t.height = dice_between(&g->dice, RISKYBIRDS_PX(50), RISKYBIRDS_PX(90));
    t.y = dice_between(&g->dice, RISKYBIRDS_CEILING, RISKYBIRDS_SKIM - t.height);
    t.push = dice_between(&g->dice, 30, 70);
    t.push = dice_below(&g->dice, 2) == 0 ? -t.push : t.push;
    return t;
}

/* A stray flying low, where taking it in is a risk. */
static struct riskybirds_thing a_stray(struct riskybirds *g) {
    struct riskybirds_thing t = {.kind = RISKYBIRDS_STRAY, .x = RISKYBIRDS_WIDTH + RISKYBIRDS_PX(10)};
    t.y = dice_between(&g->dice, RISKYBIRDS_PX(150), RISKYBIRDS_PX(250));
    return t;
}

/* One step of a countdown: true when it has run out, and it is then set to a number from `next` to half as much again. */
static bool has_come(struct riskybirds *g, uint32_t *until, uint32_t next) {
    if (*until != 0) {
        (*until)--;
        return false;
    }
    *until = next + dice_below(&g->dice, next / 2u + 1u);
    return true;
}

/* What enters the field this step: a hazard (one in three a reed), a gust, a stray while the flock has room. */
static void let_things_come(struct riskybirds *g) {
    if (has_come(g, &g->until_hazard, riskybirds_hazard_gap(g->ticks))) {
        put(g, dice_below(&g->dice, 3) == 0 ? a_reed(g) : a_wave(g));
    }
    if (has_come(g, &g->until_gust, 100)) {
        put(g, a_gust(g));
    }
    if (has_come(g, &g->until_stray, 160) && g->followers < RISKYBIRDS_FLOCK_MOST) {
        put(g, a_stray(g));
    }
}

/* ── the flock ─────────────────────────────────────────────────────────── */

static bool within_reach(int32_t a, int32_t b) {
    return a - b < RISKYBIRDS_REACH && b - a < RISKYBIRDS_REACH;
}

/* A stray the leader passes close to joins the flock, while it has room. */
static void take_in_strays(struct riskybirds *g) {
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        struct riskybirds_thing *t = &g->thing[i];
        bool near = t->kind == RISKYBIRDS_STRAY && within_reach(t->x, RISKYBIRDS_LEADER_X) && within_reach(t->y, g->y);
        if (near && g->followers < RISKYBIRDS_FLOCK_MOST) {
            t->kind = RISKYBIRDS_NOTHING;
            g->followers++;
            g->joined++;
        }
    }
}

/* Followers that touch a swell or a reed leave the flock; those behind close up. */
static void lose_followers(struct riskybirds *g) {
    uint32_t hit = 0;
    for (uint32_t i = 0; i < g->followers; i++) {
        struct riskybirds_point at = riskybirds_follower(g, i);
        hit += hits_anything(g, at.x, at.y) ? 1u : 0u;
    }
    g->followers -= hit;
    g->lost += hit;
}

static bool leader_is_lost(const struct riskybirds *g) {
    return g->y + RISKYBIRDS_BODY >= RISKYBIRDS_WATER || hits_anything(g, RISKYBIRDS_LEADER_X, g->y);
}

/* ── a run ─────────────────────────────────────────────────────────────── */

void riskybirds_new(struct riskybirds *g, uint64_t seed) {
    memset(g, 0, sizeof *g);
    dice_seed(&g->dice, seed);
    g->y = RISKYBIRDS_START_Y;
    g->followers = RISKYBIRDS_FLOCK_START;
    g->until_hazard = GAP_START;
    g->until_gust = 45;
    g->until_stray = 90;
    for (uint32_t i = 0; i < RISKYBIRDS_TRAIL; i++) {
        g->trail[i] = RISKYBIRDS_START_Y;
    }
}

void riskybirds_pause(struct riskybirds *g, bool paused) {
    g->paused = paused && !g->over;
}

void riskybirds_step(struct riskybirds *g, int32_t steer) {
    uint32_t gain;
    if (g->over || g->paused) {
        return;
    }
    g->ticks++;
    fly_the_leader(g, steer);
    gather_speed(g);
    drift(g, riskybirds_speed(g));
    let_things_come(g);
    take_in_strays(g);
    lose_followers(g);
    if (leader_is_lost(g)) {
        g->over = true;
        return;
    }
    gain = g->y >= RISKYBIRDS_HAVEN ? riskybirds_gain(riskybirds_speed(g), g->followers, g->skimming) : 0;
    g->score = at_most(g->score + at_most(gain, RISKYBIRDS_SCORE_MOST), RISKYBIRDS_SCORE_MOST);
}

uint32_t riskybirds_steps_due(int64_t *owed_us, int64_t elapsed_us) {
    int64_t steps;
    if (elapsed_us > 0) {
        *owed_us += elapsed_us < STALL_US ? elapsed_us : STALL_US;
    }
    steps = *owed_us / RISKYBIRDS_STEP_US;
    if (steps > (int64_t)RISKYBIRDS_STEPS_MOST) {
        *owed_us = 0;
        return RISKYBIRDS_STEPS_MOST;
    }
    *owed_us -= steps * RISKYBIRDS_STEP_US;
    return (uint32_t)steps;
}
