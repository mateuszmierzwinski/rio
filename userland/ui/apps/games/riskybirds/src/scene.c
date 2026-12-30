#include "scene.h"

#include <string.h>

#include "plumage.h"
#include "scenery.h"

#define FALL 40          /* what a step adds to a lost bird's fall */
#define SPRAY_OF_A_SPLASH 9u
#define FEATHERS_OF_A_LOSS 4u
#define SPARKS_OF_A_JOIN 7u
#define SKIM_SPRAY_EVERY 2u /* steps between two drops thrown up by a skimming leader */

void scene_new(struct scene *s, uint64_t seed) {
    memset(s, 0, sizeof *s);
    dice_seed(&s->chance, seed);
    for (uint32_t stage = 1; stage < LORE_STAGES; stage++) {
        s->begun[stage] = SCENERY_NOT_YET;
    }
    s->begun[0] = SCENERY_ALWAYS;
}

void scene_new_in_stage(struct scene *s, uint64_t seed, uint32_t stage) {
    scene_new(s, seed);
    s->stage = stage < LORE_STAGES ? stage : LORE_STAGES - 1u;
    for (uint32_t earlier = 1; earlier <= s->stage; earlier++) {
        s->begun[earlier] = SCENERY_ALWAYS;
    }
}

uint32_t scene_count_up(uint32_t shown, uint32_t actual) {
    uint32_t left = shown >= actual ? 0 : actual - shown;
    return actual - left + left / 8u + (left % 8u != 0 ? 1u : 0u);
}

int32_t scene_dip_pixels(uint32_t left) {
    uint32_t bounded = left < SCENE_DIP_STEPS ? left : SCENE_DIP_STEPS;
    return (int32_t)((bounded * 3u + SCENE_DIP_STEPS - 1u) / SCENE_DIP_STEPS);
}

uint32_t scene_lost_bits(const struct riskybirds *after, uint32_t followers) {
    struct riskybirds as_it_was = *after;
    uint32_t bits = 0;
    as_it_was.followers = followers < RISKYBIRDS_FLOCK_MOST ? followers : RISKYBIRDS_FLOCK_MOST;
    for (uint32_t i = 0; i < as_it_was.followers; i++) {
        struct riskybirds_point at = riskybirds_follower(&as_it_was, i);
        for (uint32_t t = 0; t < RISKYBIRDS_THINGS; t++) {
            bits |= riskybirds_hits(&after->thing[t], at.x, at.y) ? 1u << i : 0u;
        }
    }
    return bits;
}

struct riskybirds_point scene_way(struct riskybirds_point from, struct riskybirds_point to, int32_t share) {
    int64_t left = share < 0 ? 256 : (share > 256 ? 0 : 256 - share);
    int64_t eased = 65536 - left * left; /* out of 65536: fast at first, slow at the end */
    return (struct riskybirds_point){from.x + (int32_t)((to.x - from.x) * eased / 65536),
                                     from.y + (int32_t)((to.y - from.y) * eased / 65536)};
}

/* ── motes thrown ──────────────────────────────────────────────────────── */

static int32_t chance_between(struct scene *s, int32_t low, int32_t high) {
    return dice_between(&s->chance, low, high);
}

/* `count` motes of a kind thrown from a point, each its own way within the given speeds. */
static void throw_motes(struct scene *s, struct mote like, uint32_t count, int32_t spread) {
    for (uint32_t i = 0; i < count; i++) {
        struct mote m = like;
        m.vx += chance_between(s, -spread, spread);
        m.vy += chance_between(s, -spread, spread / 4);
        m.life += (uint32_t)chance_between(s, 0, (int32_t)like.life / 2);
        (void)motes_add(&s->motes, m); /* a full pool: this one is not seen */
    }
}

static void splash(struct scene *s, int32_t x) {
    const struct mote drop = {.kind = MOTES_SPRAY, .x = x, .y = RISKYBIRDS_WATER - 256, .vy = -620, .life = 26};
    throw_motes(s, drop, SPRAY_OF_A_SPLASH, 420);
}

static void feathers(struct scene *s, int32_t x, int32_t y) {
    const struct mote feather = {.kind = MOTES_FEATHER, .x = x, .y = y, .vy = -120, .life = 70};
    throw_motes(s, feather, FEATHERS_OF_A_LOSS, 300);
}

static void sparks(struct scene *s, struct riskybirds_point at) {
    const struct mote spark = {.kind = MOTES_SPARK, .x = at.x, .y = at.y, .vy = -200, .life = 18};
    throw_motes(s, spark, SPARKS_OF_A_JOIN, 360);
}

/* ── the lost ──────────────────────────────────────────────────────────── */

/* A bird begins to fall from where it was lost, feathers flying; with no room for it, it is not shown. */
static void let_fall(struct scene *s, struct riskybirds_point from, bool leader) {
    feathers(s, from.x, from.y);
    for (uint32_t i = 0; i < SCENE_BIRDS; i++) {
        if (!s->faller[i].falling) {
            s->faller[i] = (struct scene_faller){.falling = true, .leader = leader, .x = from.x, .y = from.y, .vy = -260};
            return;
        }
    }
}

/* What falls goes on falling, carried back by the air; at the water it is gone in a splash. */
static void fall_on(struct scene *s, int32_t drift) {
    for (uint32_t i = 0; i < SCENE_BIRDS; i++) {
        struct scene_faller *f = &s->faller[i];
        if (!f->falling) {
            continue;
        }
        f->vy += FALL;
        f->y += f->vy;
        f->x -= drift / 2;
        f->turn++;
        if (f->y >= RISKYBIRDS_WATER) {
            f->falling = false;
            splash(s, f->x);
        }
    }
}

/* The followers the step lost begin to fall, and the picture dips. */
static void see_the_lost(struct scene *s, const struct riskybirds *before, const struct riskybirds *after) {
    uint32_t lost = after->lost - before->lost, bits;
    struct riskybirds as_it_was = *after;
    if (lost == 0) {
        return;
    }
    as_it_was.followers = after->followers + lost;
    bits = scene_lost_bits(after, as_it_was.followers);
    for (uint32_t i = 0; i < RISKYBIRDS_FLOCK_MOST; i++) {
        if ((bits >> i & 1u) != 0) {
            let_fall(s, riskybirds_follower(&as_it_was, i), false);
        }
    }
    s->dip = SCENE_DIP_STEPS;
}

/* ── one step ──────────────────────────────────────────────────────────── */

/* The change of height in the last step of the path `back` birds behind the leader. */
static int32_t climb_of(const struct riskybirds *run, uint32_t back) {
    uint32_t now = run->ticks - back * RISKYBIRDS_DELAY;
    return run->trail[now % RISKYBIRDS_TRAIL] - run->trail[(now - 1u) % RISKYBIRDS_TRAIL];
}

static void beat_the_wings(struct scene *s, const struct riskybirds *run) {
    for (uint32_t bird = 0; bird < SCENE_BIRDS; bird++) {
        s->phase[bird] += plumage_beat(run->ticks > bird * RISKYBIRDS_DELAY ? climb_of(run, bird) : 0);
    }
}

/* A stage that began in this step is marked where the flock was. */
static void mark_the_stage(struct scene *s, uint32_t ticks) {
    uint32_t stage = lore_stage_at(ticks);
    for (uint32_t begins = s->stage + 1u; begins <= stage; begins++) {
        s->begun[begins] = s->scroll;
    }
    s->stage = stage > s->stage ? stage : s->stage;
}

/* What moves whether the flight goes on or not. */
static void live_on(struct scene *s, const struct riskybirds *run, int32_t drift) {
    s->clock++;
    motes_step(&s->motes, drift, RISKYBIRDS_WATER);
    fall_on(s, drift);
    s->joining -= s->joining != 0 ? 1u : 0u;
    s->dip -= s->dip != 0 ? 1u : 0u;
    s->shown_score = scene_count_up(s->shown_score, run->score);
}

static void see_the_joined(struct scene *s, const struct riskybirds *before, const struct riskybirds *after) {
    if (after->joined > before->joined) {
        s->joining = SCENE_JOIN_STEPS;
        s->joined_at = (struct riskybirds_point){RISKYBIRDS_LEADER_X + RISKYBIRDS_REACH / 2, after->y};
        sparks(s, s->joined_at);
    }
}

static void see_the_end(struct scene *s, const struct riskybirds *before, const struct riskybirds *after) {
    if (after->over && !before->over) {
        let_fall(s, (struct riskybirds_point){RISKYBIRDS_LEADER_X, after->y}, true);
        s->dip = SCENE_DIP_STEPS;
    }
}

void scene_follow(struct scene *s, const struct riskybirds *before, const struct riskybirds *after) {
    int32_t speed = riskybirds_speed(after);
    if (after->ticks == before->ticks) {
        return;
    }
    if (after->ticks != before->ticks + 1u) {
        scene_new(s, dice_next(&s->chance));
    }
    s->scroll += speed;
    mark_the_stage(s, after->ticks);
    beat_the_wings(s, after);
    see_the_joined(s, before, after);
    see_the_lost(s, before, after);
    see_the_end(s, before, after);
    if (after->skimming && after->ticks % SKIM_SPRAY_EVERY == 0) {
        throw_motes(s, (struct mote){.kind = MOTES_SPRAY, .x = RISKYBIRDS_LEADER_X - 1024, .y = RISKYBIRDS_WATER - 256,
                                     .vx = -speed / 2, .vy = -300, .life = 16}, 1, 160);
    }
    live_on(s, after, speed);
}

void scene_drift(struct scene *s, const struct riskybirds *run) {
    if (run->over) {
        s->settled += s->settled < SCENE_SETTLE_STEPS ? 1u : 0u;
    }
    for (uint32_t bird = 0; bird < SCENE_BIRDS; bird++) {
        s->phase[bird] += PLUMAGE_CRUISE;
    }
    live_on(s, run, 0);
}

bool scene_is_settling(const struct scene *s, const struct riskybirds *run) {
    return run->over && s->settled < SCENE_SETTLE_STEPS;
}
