/* flock: the birds: the leader with its light, the followers in their
 * ragged line (each a little its own bird, each beating its wings for the
 * path it flies), a stray that can be taken in, one on its way to its place
 * in the flock, a lost one falling to the water, and the wake a skimming
 * leader draws on it. */
#include "brush.h"
#include "painting.h"
#include "plumage.h"
#include "scenery.h"

#define WAKE_MARKS 6u
#define WAKE_STEPS 3u /* steps of the leader's path from one mark of its wake to the next */

static const struct palette_rgb accent = {46, 204, 180}; /* the desktop's own, and the leader's since the first Risky Birds */
static const float body_fore[6] = {6.0f, -0.5f, -2.0f, -3.2f, -9.0f, 0.0f};
static const float body_aft[6] = {6.0f, -0.5f, -9.0f, 0.0f, -1.5f, 3.0f};
static const float neck[6] = {3.5f, -2.4f, 3.5f, 1.2f, 13.0f, -1.8f};
static const float head[6] = {11.0f, -3.4f, 16.5f, -1.4f, 11.0f, 0.2f};
static const float tail[6] = {-6.0f, -1.5f, -14.0f, 0.2f, -6.0f, 1.5f};

static canvas_color of(const struct painting *p, uint32_t which, uint8_t alpha) {
    return brush_colour(p->palette.colour[which], alpha);
}

static float px(int32_t length) {
    return (float)length / 256.0f;
}

/* ── one bird ──────────────────────────────────────────────────────────── */

/* A part of a bird, given at the common size with the bird's middle at (0, 0), drawn where the bird is, as it tips. */
static void paint_a_part(struct canvas *c, const struct painting_bird *bird, const float part[6], canvas_color colour) {
    float placed[6], slope = (float)bird->tilt / 256.0f;
    for (int32_t corner = 0; corner < 3; corner++) {
        float forward = part[corner * 2] * bird->plumage.size;
        placed[corner * 2] = bird->x + forward;
        placed[corner * 2 + 1] = bird->y + part[corner * 2 + 1] * bird->plumage.size + forward * slope;
    }
    brush_triangle(c, placed, colour);
}

/* The wing on the far side: one blade, a little ahead in its beat, seen behind the body and in its shade. */
static void paint_the_far_wing(struct canvas *c, const struct painting_bird *bird) {
    struct plumage_wing w = plumage_wing_at(bird->phase + bird->plumage.ahead + 20u);
    const float blade[6] = {4.5f, -1.5f, -2.0f, -1.0f, 1.5f + w.tip_x * 0.8f, -1.5f + w.tip_y * 0.8f};
    paint_a_part(c, bird, blade, bird->shade);
}

/* The near wing: broad from the shoulder to its bend in the body's colour, and the dark flight feathers beyond. */
static void paint_the_near_wing(struct canvas *c, const struct painting_bird *bird) {
    struct plumage_wing w = plumage_wing_at(bird->phase + bird->plumage.ahead);
    float ex = w.elbow_x, ey = -1.5f + w.elbow_y, tx = w.tip_x, ty = -1.5f + w.tip_y;
    const float arm_fore[6] = {4.5f, -1.5f, -5.0f, -1.0f, ex + 3.5f, ey};
    const float arm_aft[6] = {-5.0f, -1.0f, ex + 3.5f, ey, ex - 4.5f, ey};
    const float hand[6] = {ex + 3.5f, ey, ex - 4.5f, ey, tx, ty};
    paint_a_part(c, bird, arm_fore, bird->body);
    paint_a_part(c, bird, arm_aft, bird->body);
    paint_a_part(c, bird, hand, bird->wing);
}

void painting_a_bird(struct canvas *c, const struct painting_bird *bird) {
    paint_the_far_wing(c, bird);
    paint_a_part(c, bird, tail, bird->wing);
    paint_a_part(c, bird, body_fore, bird->body);
    paint_a_part(c, bird, body_aft, bird->body);
    paint_a_part(c, bird, neck, bird->body);
    paint_a_part(c, bird, head, bird->body);
    paint_the_near_wing(c, bird);
}

/* ── the flock ─────────────────────────────────────────────────────────── */

/* A body's colour made a little duskier, as one follower differs from the next. */
static canvas_color dusked(const struct painting *p, uint8_t dusk) {
    return brush_colour(palette_mix(p->palette.colour[PALETTE_BODY], p->palette.colour[PALETTE_WING], dusk * 2), 255);
}

/* The change of height a step of the path `back` birds behind the leader. */
static int32_t climb_of(const struct riskybirds *run, uint32_t back) {
    uint32_t now = run->ticks - back * RISKYBIRDS_DELAY;
    return run->trail[now % RISKYBIRDS_TRAIL] - run->trail[(now - 1u) % RISKYBIRDS_TRAIL];
}

/* Where follower `index` is drawn: its place, or on its way there for the last one while a stray is joining. */
static struct riskybirds_point place_of(const struct painting *p, uint32_t index) {
    struct riskybirds_point place = riskybirds_follower(p->run, index);
    uint32_t left = p->scene->joining;
    if (left == 0 || index + 1u != p->run->followers) {
        return place;
    }
    return scene_way(p->scene->joined_at, place, (int32_t)((SCENE_JOIN_STEPS - left) * 256u / SCENE_JOIN_STEPS));
}

static void paint_a_follower(const struct painting *p, uint32_t index) {
    struct riskybirds_point at = place_of(p, index);
    struct painting_bird bird = {.x = px(at.x), .y = px(at.y), .plumage = plumage_of_follower(index)};
    bird.phase = p->scene->phase[index + 1u];
    bird.tilt = plumage_tilt(climb_of(p->run, index + 1u));
    bird.body = dusked(p, bird.plumage.dusk);
    bird.shade = dusked(p, 90);
    bird.wing = of(p, PALETTE_WING, 255);
    painting_a_bird(p->c, &bird);
}

/* The leader: a soft light around it (stronger while it skims), a pale body, wings of the accent. */
static void paint_the_leader(const struct painting *p) {
    struct painting_bird bird = {.x = px(RISKYBIRDS_LEADER_X), .y = px(p->run->y), .plumage = plumage_of_leader()};
    bird.phase = p->scene->phase[0];
    bird.tilt = plumage_tilt(p->run->climb);
    bird.body = of(p, PALETTE_BODY, 255);
    bird.shade = brush_colour(palette_mix(accent, p->palette.colour[PALETTE_WING], 110), 255);
    bird.wing = brush_colour(accent, 255);
    brush_disc(p->c, (int32_t)bird.x, (int32_t)bird.y, 17, of(p, PALETTE_FOAM, p->run->skimming ? 40 : 20));
    brush_disc(p->c, (int32_t)bird.x, (int32_t)bird.y, 10, of(p, PALETTE_FOAM, p->run->skimming ? 54 : 30));
    painting_a_bird(p->c, &bird);
}

/* A stray: a bird alone, greyer than the flock's, a small light over it that says it can be taken in. */
static void paint_a_stray(const struct painting *p, const struct riskybirds_thing *t, uint32_t which) {
    struct painting_bird bird = {.x = px(t->x), .y = px(t->y), .plumage = plumage_of_follower(which + 3u)};
    int32_t pulse = scenery_wave(p->scene->clock * 40u + which * 97u);
    bird.phase = p->scene->clock * PLUMAGE_CRUISE;
    bird.body = dusked(p, 40);
    bird.shade = dusked(p, 100);
    bird.wing = of(p, PALETTE_WING, 255);
    painting_a_bird(p->c, &bird);
    if (pulse > -128) {
        uint8_t alpha = (uint8_t)(100 + (pulse + 128) * 150 / 384);
        brush_over(p->c, (struct canvas_rect){(int32_t)bird.x - 3, (int32_t)bird.y - 19, 7, 1}, brush_colour(accent, alpha));
        brush_over(p->c, (struct canvas_rect){(int32_t)bird.x, (int32_t)bird.y - 22, 1, 7}, brush_colour(accent, alpha));
    }
}

/* A lost bird falling: its wings thrown up, its bill down, turning as it goes. */
static void paint_a_faller(const struct painting *p, const struct scene_faller *f) {
    struct painting_bird bird = {.x = px(f->x), .y = px(f->y), .plumage = f->leader ? plumage_of_leader() : plumage_of_follower(1)};
    bird.phase = (f->turn & 2u) != 0 ? 0u : 36u;
    bird.tilt = PLUMAGE_TILT_MOST + (int32_t)(f->turn < 12u ? f->turn * 10u : 120u);
    bird.body = of(p, PALETTE_BODY, 200);
    bird.shade = dusked(p, 90);
    bird.wing = f->leader ? brush_colour(accent, 220) : of(p, PALETTE_WING, 200);
    painting_a_bird(p->c, &bird);
}

/* The wake of a skimming leader: lights on the water under where it flew low, fading behind it. */
static void paint_the_wake(const struct painting *p) {
    int32_t speed = riskybirds_speed(p->run) / 256;
    for (uint32_t mark = 0; mark < WAKE_MARKS && !p->run->over; mark++) {
        uint32_t ago = mark * WAKE_STEPS;
        int32_t x = RISKYBIRDS_LEADER_X / 256 - (int32_t)ago * speed, wide = 16 + (int32_t)mark * 5;
        if (p->run->ticks > ago && p->run->trail[(p->run->ticks - ago) % RISKYBIRDS_TRAIL] >= RISKYBIRDS_SKIM) {
            brush_over(p->c, (struct canvas_rect){x - wide / 2, PAINTING_WATER + 1 + (int32_t)mark, wide, 1},
                       brush_colour(accent, (uint8_t)(170u - mark * 24u)));
        }
    }
}

void flock_paint(const struct painting *p) {
    paint_the_wake(p);
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        if (p->run->thing[i].kind == RISKYBIRDS_STRAY) {
            paint_a_stray(p, &p->run->thing[i], i);
        }
    }
    for (uint32_t i = p->run->followers; i-- > 0;) {
        paint_a_follower(p, i);
    }
    if (!p->run->over) {
        paint_the_leader(p);
    }
    for (uint32_t i = 0; i < SCENE_BIRDS; i++) {
        if (p->scene->faller[i].falling) {
            paint_a_faller(p, &p->scene->faller[i]);
        }
    }
}
