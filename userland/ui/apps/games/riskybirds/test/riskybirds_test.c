/* riskybirds: a seed and its steering give one run, hazards' edges, the flock, the score, the difficulty's bounds, pause, the step's clock. */
#include "riskybirds.h"

#include <stddef.h>
#include <string.h>

#include "check.h"

#define PX(n) RISKYBIRDS_PX(n)
#define NEVER 0x7fffffffu /* a countdown that does not run out in a test */
#define AN_HOUR (3600u * RISKYBIRDS_STEPS_A_SECOND)

/* A run in which nothing comes by itself: only what the test puts there. */
static struct riskybirds empty_run(void) {
    struct riskybirds g;
    riskybirds_new(&g, 1);
    g.until_hazard = g.until_gust = g.until_stray = NEVER;
    return g;
}

static struct riskybirds_thing reed(int32_t x, int32_t width, int32_t height) {
    return (struct riskybirds_thing){.kind = RISKYBIRDS_REED, .x = x, .width = width, .height = height};
}

static bool same_run(const struct riskybirds *a, const struct riskybirds *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

/* Steering as a player might: from a seeded source, held for a while each time. */
static int32_t recorded_steer(struct dice *tape, uint32_t tick, int32_t *held) {
    if (tick % 7u == 0) {
        *held = (int32_t)dice_below(tape, 5) - 3; /* climbing more often than not: -3 .. 1 */
    }
    return *held;
}

/* ── one seed, one run ─────────────────────────────────────────────────── */

static void test_a_seed_and_its_steering_give_one_run(void) {
    static struct riskybirds a, b;
    struct dice tape_a, tape_b;
    int32_t held_a = 0, held_b = 0;
    uint32_t tick = 0;
    riskybirds_new(&a, 77), riskybirds_new(&b, 77);
    dice_seed(&tape_a, 5), dice_seed(&tape_b, 5);
    for (; tick < 6000u && !a.over; tick++) {
        riskybirds_step(&a, recorded_steer(&tape_a, tick, &held_a));
        riskybirds_step(&b, recorded_steer(&tape_b, tick, &held_b));
        CHECK(same_run(&a, &b));
    }
    CHECK(tick > 100u && a.ticks == tick);
}

static void test_another_seed_or_other_steering_is_another_run(void) {
    static struct riskybirds a, b, c;
    riskybirds_new(&a, 77), riskybirds_new(&b, 78), riskybirds_new(&c, 77);
    for (uint32_t tick = 0; tick < 400u; tick++) {
        riskybirds_step(&a, -1), riskybirds_step(&b, -1), riskybirds_step(&c, tick < 200u ? -1 : 0);
    }
    CHECK(memcmp(a.thing, b.thing, sizeof a.thing) != 0); /* other things come */
    CHECK(a.y != c.y);                                    /* and other steering flies elsewhere */
}

/* ── hazards' edges ────────────────────────────────────────────────────── */

static void test_a_reed_edge_by_edge(void) {
    struct riskybirds_thing r = reed(PX(100), PX(6), PX(80));
    int32_t top = RISKYBIRDS_WATER - PX(80), clear = top - RISKYBIRDS_BODY - 1;
    CHECK(riskybirds_top_at(&r, PX(103)) == top);
    CHECK(!riskybirds_hits(&r, PX(100) - 1, top));         /* just left of it */
    CHECK(riskybirds_hits(&r, PX(100), top));              /* its left edge */
    CHECK(riskybirds_hits(&r, PX(106), top));              /* its right edge */
    CHECK(!riskybirds_hits(&r, PX(106) + 1, top));         /* just right of it */
    CHECK(!riskybirds_hits(&r, PX(103), clear));           /* the body just clears its top */
    CHECK(riskybirds_hits(&r, PX(103), clear + 1));        /* and just touches it */
    CHECK(riskybirds_hits(&r, PX(103), RISKYBIRDS_WATER)); /* below the top */
}

static void test_a_swell_edge_by_edge(void) {
    struct riskybirds_thing w = {.kind = RISKYBIRDS_WAVE, .x = PX(200), .width = PX(80), .height = PX(40)};
    CHECK(riskybirds_top_at(&w, PX(240)) == RISKYBIRDS_WATER - PX(40)); /* highest in the middle */
    CHECK(riskybirds_top_at(&w, PX(220)) == RISKYBIRDS_WATER - PX(20)); /* half way up its side */
    CHECK(riskybirds_top_at(&w, PX(260)) == RISKYBIRDS_WATER - PX(20));
    CHECK(riskybirds_top_at(&w, PX(200)) == RISKYBIRDS_WATER);          /* level with the water at its edges */
    CHECK(riskybirds_top_at(&w, PX(280)) == RISKYBIRDS_WATER);
    CHECK(riskybirds_top_at(&w, PX(199)) == RISKYBIRDS_WATER && riskybirds_top_at(&w, PX(900)) == RISKYBIRDS_WATER);
    CHECK(riskybirds_hits(&w, PX(240), RISKYBIRDS_WATER - PX(40) - RISKYBIRDS_BODY));
    CHECK(!riskybirds_hits(&w, PX(240), RISKYBIRDS_WATER - PX(40) - RISKYBIRDS_BODY - 1));
    CHECK(!riskybirds_hits(&w, PX(200), RISKYBIRDS_WATER - PX(10))); /* at its edge there is nothing to touch */
    CHECK(!riskybirds_hits(&w, PX(281), RISKYBIRDS_WATER - PX(1)));
    CHECK(riskybirds_hits(&w, PX(279), RISKYBIRDS_WATER - RISKYBIRDS_BODY)); /* its last pixel is a ripple, and is touched low down */
}

static void test_what_is_no_hazard_touches_nothing(void) {
    struct riskybirds_thing nothing = {.kind = RISKYBIRDS_NOTHING, .x = 0, .width = PX(640), .height = PX(200)};
    struct riskybirds_thing gust = nothing, stray = nothing, flat = {.kind = RISKYBIRDS_WAVE, .x = PX(10), .height = PX(50)};
    gust.kind = RISKYBIRDS_GUST, stray.kind = RISKYBIRDS_STRAY;
    CHECK(!riskybirds_hits(&nothing, PX(100), RISKYBIRDS_WATER - PX(1)));
    CHECK(!riskybirds_hits(&gust, PX(100), RISKYBIRDS_WATER - PX(1)));
    CHECK(!riskybirds_hits(&stray, PX(100), RISKYBIRDS_WATER - PX(1)));
    CHECK(!riskybirds_hits(&flat, PX(10), RISKYBIRDS_WATER - PX(1))); /* a swell of no width */
}

static void test_a_gust_edge_by_edge(void) {
    struct riskybirds_thing gust = {.kind = RISKYBIRDS_GUST, .x = PX(100), .y = PX(50), .width = PX(200), .height = PX(60), .push = 40};
    struct riskybirds_thing not_a_gust = gust;
    not_a_gust.kind = RISKYBIRDS_REED;
    CHECK(riskybirds_in_gust(&gust, PX(100), PX(50)) && riskybirds_in_gust(&gust, PX(300), PX(110)));
    CHECK(!riskybirds_in_gust(&gust, PX(100) - 1, PX(80)) && !riskybirds_in_gust(&gust, PX(300) + 1, PX(80)));
    CHECK(!riskybirds_in_gust(&gust, PX(200), PX(50) - 1) && !riskybirds_in_gust(&gust, PX(200), PX(110) + 1));
    CHECK(!riskybirds_in_gust(&not_a_gust, PX(200), PX(80)));
}

/* ── the leader ────────────────────────────────────────────────────────── */

static void test_steering_and_sinking(void) {
    struct riskybirds up = empty_run(), down = empty_run(), glide = empty_run();
    for (int i = 0; i < 20; i++) {
        riskybirds_step(&up, -1), riskybirds_step(&down, 1), riskybirds_step(&glide, 0);
    }
    CHECK(up.y < RISKYBIRDS_START_Y - PX(20) && down.y > RISKYBIRDS_START_Y + PX(20));
    CHECK(glide.y > RISKYBIRDS_START_Y && glide.y < RISKYBIRDS_START_Y + PX(10)); /* sinking, slowly */
    riskybirds_step(&up, -1000000), riskybirds_step(&down, 1000000);              /* any number steers by its sign only */
    CHECK(up.climb < 0 && up.climb > -PX(4) && down.climb > 0 && down.climb < PX(4));
    for (int i = 0; i < 200; i++) {
        riskybirds_step(&up, -1);
    }
    CHECK(up.y == RISKYBIRDS_CEILING && up.climb == 0 && !up.over); /* the ceiling holds it */
}

static void test_the_wind_pushes_the_leader(void) {
    struct riskybirds calm = empty_run(), blown = empty_run(), lifted = empty_run();
    blown.thing[0] = (struct riskybirds_thing){.kind = RISKYBIRDS_GUST, .x = 0, .y = PX(60), .width = PX(640), .height = PX(120), .push = 60};
    lifted.thing[0] = blown.thing[0];
    lifted.thing[0].push = -60;
    for (int i = 0; i < 10; i++) {
        riskybirds_step(&calm, 0), riskybirds_step(&blown, 0), riskybirds_step(&lifted, 0);
    }
    CHECK(blown.y > calm.y + PX(5) && lifted.y < calm.y - PX(5));
    for (int i = 0; i < 30; i++) {
        riskybirds_step(&blown, -1);
    }
    CHECK(blown.y < RISKYBIRDS_START_Y); /* steering is stronger than any wind */
}

static void test_the_leader_lost_ends_the_run(void) {
    struct riskybirds g = empty_run(), wet = empty_run(), ended;
    g.thing[0] = reed(RISKYBIRDS_LEADER_X - PX(1), PX(20), PX(250));
    riskybirds_step(&g, 0);
    CHECK(g.over && g.ticks == 1 && g.score == 0); /* the step that ends the run scores nothing */
    memcpy(&ended, &g, sizeof g);
    riskybirds_step(&g, -1), riskybirds_step(&g, 1);
    CHECK(same_run(&g, &ended)); /* over is over */
    wet.y = RISKYBIRDS_WATER - RISKYBIRDS_BODY - PX(3);
    riskybirds_step(&wet, 0);
    CHECK(!wet.over); /* just above the water still */
    for (int i = 0; i < 40 && !wet.over; i++) {
        riskybirds_step(&wet, 1);
    }
    CHECK(wet.over && wet.y + RISKYBIRDS_BODY >= RISKYBIRDS_WATER);
}

static void test_diving_without_end_ends_in_the_water(void) {
    static struct riskybirds g;
    riskybirds_new(&g, 4);
    for (int i = 0; i < 400; i++) {
        riskybirds_step(&g, 1);
    }
    CHECK(g.over && g.ticks < 400u);
}

/* ── the flock ─────────────────────────────────────────────────────────── */

static void test_followers_fly_the_leaders_path_later(void) {
    struct riskybirds g = empty_run();
    int32_t flown[200];
    flown[0] = g.y;
    for (uint32_t tick = 1; tick < 200u; tick++) {
        riskybirds_step(&g, tick < 60u ? -1 : (tick < 120u ? 1 : 0));
        flown[tick] = g.y;
    }
    CHECK(!g.over && g.ticks == 199u);
    g.followers = RISKYBIRDS_FLOCK_MOST;
    for (uint32_t i = 0; i < RISKYBIRDS_FLOCK_MOST; i++) {
        struct riskybirds_point at = riskybirds_follower(&g, i);
        int32_t stagger = (i % 2u) != 0 ? RISKYBIRDS_STAGGER : -RISKYBIRDS_STAGGER;
        CHECK(at.x == RISKYBIRDS_LEADER_X - (int32_t)(i + 1u) * RISKYBIRDS_SPACING);
        CHECK(at.y == flown[199u - (i + 1u) * RISKYBIRDS_DELAY] + stagger);
    }
}

static void test_a_new_flock_is_in_line(void) {
    struct riskybirds g = empty_run();
    CHECK(g.followers == RISKYBIRDS_FLOCK_START && g.lost == 0 && g.joined == 0);
    CHECK(riskybirds_follower(&g, 0).y == RISKYBIRDS_START_Y - RISKYBIRDS_STAGGER);
    CHECK(riskybirds_follower(&g, 1).y == RISKYBIRDS_START_Y + RISKYBIRDS_STAGGER);
}

static void test_a_follower_that_touches_is_lost(void) {
    struct riskybirds g = empty_run();
    struct riskybirds_point first = riskybirds_follower(&g, 0);
    g.thing[0] = reed(first.x - PX(4), PX(14), PX(250)); /* over the first follower after its step to the left, short of the leader and the second */
    riskybirds_step(&g, 0);
    CHECK(!g.over && g.followers == RISKYBIRDS_FLOCK_START - 1u && g.lost == 1);
    g.thing[0].kind = RISKYBIRDS_NOTHING;
    riskybirds_step(&g, 0);
    CHECK(g.followers == RISKYBIRDS_FLOCK_START - 1u && g.lost == 1); /* the others fly on */
}

static void test_a_whole_flock_can_be_lost_at_once(void) {
    struct riskybirds g = empty_run();
    g.followers = RISKYBIRDS_FLOCK_MOST;
    g.thing[0] = reed(0, RISKYBIRDS_LEADER_X - PX(10), PX(250)); /* a wall under all of them, short of the leader */
    riskybirds_step(&g, 0);
    CHECK(!g.over && g.followers == 0 && g.lost == RISKYBIRDS_FLOCK_MOST);
    riskybirds_step(&g, 0);
    CHECK(!g.over && g.followers == 0 && g.lost == RISKYBIRDS_FLOCK_MOST); /* none left to lose */
}

static void test_a_stray_close_by_joins(void) {
    struct riskybirds g = empty_run();
    g.thing[0] = (struct riskybirds_thing){.kind = RISKYBIRDS_STRAY, .x = RISKYBIRDS_LEADER_X + PX(8), .y = g.y + PX(6)};
    g.thing[1] = (struct riskybirds_thing){.kind = RISKYBIRDS_STRAY, .x = RISKYBIRDS_LEADER_X + PX(8), .y = g.y + PX(40)}; /* too far below */
    riskybirds_step(&g, 0);
    CHECK(g.followers == RISKYBIRDS_FLOCK_START + 1u && g.joined == 1);
    CHECK(g.thing[0].kind == RISKYBIRDS_NOTHING && g.thing[1].kind == RISKYBIRDS_STRAY);
}

static void test_a_full_flock_takes_no_more(void) {
    struct riskybirds g = empty_run();
    g.followers = RISKYBIRDS_FLOCK_MOST;
    g.thing[0] = (struct riskybirds_thing){.kind = RISKYBIRDS_STRAY, .x = RISKYBIRDS_LEADER_X + PX(8), .y = g.y};
    riskybirds_step(&g, 0);
    CHECK(g.followers == RISKYBIRDS_FLOCK_MOST && g.joined == 0 && g.thing[0].kind == RISKYBIRDS_STRAY);
}

/* ── the score ─────────────────────────────────────────────────────────── */

static void test_what_a_step_scores(void) {
    CHECK(riskybirds_gain(PX(4), 0, false) == 4);
    CHECK(riskybirds_gain(PX(4), 2, false) == 12);         /* times the birds in the flock */
    CHECK(riskybirds_gain(PX(4), 2, true) == 24);          /* twice that skimming */
    CHECK(riskybirds_gain(PX(4) + 255, 0, false) == 4);    /* whole pixels only */
    CHECK(riskybirds_gain(0, 8, true) == 0 && riskybirds_gain(-PX(4), 8, true) == 0);
    CHECK(riskybirds_gain(PX(11), 1000000, true) == 11u * 9u * 2u); /* no flock is larger than the largest */
}

static void test_the_score_adds_up(void) {
    struct riskybirds g = empty_run();
    riskybirds_step(&g, 0);
    CHECK(g.score == riskybirds_gain(riskybirds_pace(1), RISKYBIRDS_FLOCK_START, false));
    riskybirds_step(&g, 0);
    CHECK(g.score == 2u * 12u);
    g.score = RISKYBIRDS_SCORE_MOST - 5u;
    riskybirds_step(&g, 0);
    CHECK(g.score == RISKYBIRDS_SCORE_MOST); /* held at the most */
    g.score = 0xfffffff0u;                   /* a number no run reaches */
    riskybirds_step(&g, 0);
    CHECK(g.score == RISKYBIRDS_SCORE_MOST);
}

static void test_the_haven_scores_nothing(void) {
    struct riskybirds g = empty_run(), below = empty_run();
    g.y = RISKYBIRDS_HAVEN - PX(30), below.y = RISKYBIRDS_HAVEN;
    riskybirds_step(&g, -1), riskybirds_step(&below, 0);
    CHECK(g.score == 0 && g.ticks == 1);
    CHECK(below.score == 12); /* from the haven's edge down it counts */
}

static void test_skimming_gathers_speed_and_counts_twice(void) {
    struct riskybirds g = empty_run(), high = empty_run();
    g.y = RISKYBIRDS_SKIM + PX(10);
    for (int i = 0; i < 10; i++) {
        riskybirds_step(&g, 0), riskybirds_step(&high, 0);
    }
    CHECK(g.skimming && !high.skimming && g.boost == 40 && high.boost == 0);
    CHECK(g.score == 2u * high.score);
    CHECK(riskybirds_speed(&g) == riskybirds_pace(10) + 40);
    g.boost = RISKYBIRDS_BOOST_MOST;
    riskybirds_step(&g, 0);
    CHECK(g.boost == RISKYBIRDS_BOOST_MOST); /* no more than the most */
    g.y = RISKYBIRDS_START_Y, g.boost = 12;
    riskybirds_step(&g, 0), riskybirds_step(&g, 0);
    CHECK(!g.skimming && g.boost == 0); /* lost again higher up, and never below none */
    g.y = RISKYBIRDS_SKIM - 1 - 14, g.climb = 0; /* glides to one short of the skimming height */
    riskybirds_step(&g, 0);
    CHECK(g.y == RISKYBIRDS_SKIM - 1 && !g.skimming);
    g.climb = 2; /* and one step on, exactly to it */
    riskybirds_step(&g, 0);
    CHECK(g.y >= RISKYBIRDS_SKIM && g.skimming);
}

/* ── the difficulty ────────────────────────────────────────────────────── */

static void test_the_difficulty_rises_and_stops(void) {
    CHECK(riskybirds_pace(0) == PX(4) && riskybirds_hazard_gap(0) == 60 && riskybirds_tallest(0) == PX(90));
    CHECK(riskybirds_pace(4000) > riskybirds_pace(0) && riskybirds_hazard_gap(4000) < 60 && riskybirds_tallest(4000) > PX(90));
    CHECK(riskybirds_pace(AN_HOUR) == PX(9) && riskybirds_pace(0xffffffffu) == PX(9));
    CHECK(riskybirds_hazard_gap(AN_HOUR) == 18 && riskybirds_hazard_gap(0xffffffffu) == 18);
    CHECK(riskybirds_tallest(AN_HOUR) == PX(170) && riskybirds_tallest(0xffffffffu) == PX(170));
    for (uint32_t ticks = 0; ticks < 20000u; ticks += 37u) {
        CHECK(riskybirds_pace(ticks + 37u) >= riskybirds_pace(ticks));
        CHECK(riskybirds_hazard_gap(ticks + 37u) <= riskybirds_hazard_gap(ticks));
        CHECK(riskybirds_tallest(ticks + 37u) >= riskybirds_tallest(ticks));
    }
    CHECK(RISKYBIRDS_WATER - riskybirds_tallest(0xffffffffu) == RISKYBIRDS_HAVEN); /* the tallest reaches the haven's edge and no further */
}

/* Whether everything in the run is inside its bounds. */
static bool in_bounds(const struct riskybirds *g) {
    bool ok = g->y >= RISKYBIRDS_CEILING && g->y < RISKYBIRDS_WATER && g->boost >= 0 && g->boost <= RISKYBIRDS_BOOST_MOST &&
              g->followers <= RISKYBIRDS_FLOCK_MOST && g->score <= RISKYBIRDS_SCORE_MOST &&
              riskybirds_speed(g) >= PX(4) && riskybirds_speed(g) <= PX(11);
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        const struct riskybirds_thing *t = &g->thing[i];
        bool live = t->kind != RISKYBIRDS_NOTHING;
        ok = ok && t->kind >= RISKYBIRDS_NOTHING && t->kind <= RISKYBIRDS_STRAY;
        ok = ok && (!live || (t->x + t->width >= 0 && t->x <= RISKYBIRDS_WIDTH + PX(10)));
        ok = ok && (!live || (t->height >= 0 && t->height <= PX(170) && t->push >= -70 && t->push <= 70));
    }
    return ok;
}

static void test_an_hour_in_the_air_stays_in_bounds(void) {
    static struct riskybirds g;
    uint32_t seen[RISKYBIRDS_STRAY + 1] = {0}, last_score = 0;
    riskybirds_new(&g, 2026);
    for (uint32_t tick = 0; tick < AN_HOUR; tick++) {
        riskybirds_step(&g, -1); /* at the ceiling nothing reaches the flock */
        CHECK(in_bounds(&g));
        CHECK(g.score >= last_score);
        last_score = g.score;
        seen[g.thing[tick % RISKYBIRDS_THINGS].kind]++;
    }
    CHECK(!g.over && g.ticks == AN_HOUR && g.lost == 0);
    CHECK(g.score < 200u); /* nothing is scored there: only the first steps, on the way up, counted */
    CHECK(seen[RISKYBIRDS_WAVE] > 0 && seen[RISKYBIRDS_REED] > 0 && seen[RISKYBIRDS_GUST] > 0 && seen[RISKYBIRDS_STRAY] > 0);
    CHECK(riskybirds_speed(&g) == PX(9));
}

/* An hour held in the scoring air over empty water: the score and the speed stay inside their bounds. */
static void test_an_hour_of_scoring_does_not_overflow(void) {
    struct riskybirds g = empty_run();
    g.followers = RISKYBIRDS_FLOCK_MOST;
    for (uint32_t tick = 0; tick < AN_HOUR; tick++) {
        riskybirds_step(&g, g.y > RISKYBIRDS_SKIM + PX(20) ? -1 : 0);
    }
    CHECK(!g.over && g.ticks == AN_HOUR && in_bounds(&g));
    CHECK(g.score > 100u * AN_HOUR && g.score <= 11u * 9u * 2u * AN_HOUR && g.score < RISKYBIRDS_SCORE_MOST);
}

static void test_swells_rise_to_their_peak_and_no_further(void) {
    struct riskybirds g = empty_run();
    g.thing[0] = (struct riskybirds_thing){.kind = RISKYBIRDS_WAVE, .x = RISKYBIRDS_WIDTH, .width = PX(80), .height = PX(6), .peak = PX(30), .rise = 384};
    riskybirds_step(&g, -1);
    CHECK(g.thing[0].height == PX(6) + 384 && g.thing[0].x == RISKYBIRDS_WIDTH - riskybirds_speed(&g));
    for (int i = 0; i < 60; i++) {
        riskybirds_step(&g, -1);
    }
    CHECK(g.thing[0].height == PX(30));
    for (int i = 0; i < 200; i++) {
        riskybirds_step(&g, -1);
    }
    CHECK(g.thing[0].kind == RISKYBIRDS_NOTHING); /* gone off the left */
}

static void test_a_full_field_takes_nothing_more(void) {
    struct riskybirds g = empty_run();
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        g.thing[i] = (struct riskybirds_thing){.kind = RISKYBIRDS_GUST, .x = PX(300), .y = PX(250), .width = PX(300), .height = PX(10)};
    }
    g.until_hazard = g.until_gust = g.until_stray = 0;
    riskybirds_step(&g, -1);
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        CHECK(g.thing[i].kind == RISKYBIRDS_GUST);
    }
    CHECK(g.until_hazard >= 60u && g.until_gust >= 100u && g.until_stray >= 160u); /* and the next come in their time */
}

/* ── pause ─────────────────────────────────────────────────────────────── */

static void test_pause_changes_nothing(void) {
    static struct riskybirds g, twin, held;
    riskybirds_new(&g, 9), riskybirds_new(&twin, 9);
    for (int i = 0; i < 150; i++) {
        riskybirds_step(&g, i % 3 - 1), riskybirds_step(&twin, i % 3 - 1);
    }
    riskybirds_pause(&g, true);
    memcpy(&held, &g, sizeof g);
    for (int i = 0; i < 300; i++) {
        riskybirds_step(&g, i % 3 - 1);
    }
    CHECK(g.paused && same_run(&g, &held));
    riskybirds_pause(&g, false);
    CHECK(!g.paused && same_run(&g, &twin)); /* as if it had never stopped */
    for (int i = 0; i < 150; i++) {
        riskybirds_step(&g, -1), riskybirds_step(&twin, -1);
    }
    CHECK(same_run(&g, &twin) && g.ticks == 300u);
}

static void test_a_run_that_is_over_is_not_paused(void) {
    struct riskybirds g = empty_run();
    g.over = true;
    riskybirds_pause(&g, true);
    CHECK(!g.paused);
}

/* ── the step's clock ──────────────────────────────────────────────────── */

static void test_the_steps_that_are_due(void) {
    int64_t owed = 0;
    CHECK(riskybirds_steps_due(&owed, 10000) == 0 && owed == 10000);
    CHECK(riskybirds_steps_due(&owed, 23332) == 0 && owed == 33332);
    CHECK(riskybirds_steps_due(&owed, 1) == 1 && owed == 0);         /* exactly a step */
    CHECK(riskybirds_steps_due(&owed, 70000) == 2 && owed == 3334);  /* a slow frame: two, the rest kept */
    CHECK(riskybirds_steps_due(&owed, -500000) == 0 && owed == 3334); /* a clock that ran backwards */
    CHECK(riskybirds_steps_due(&owed, 4 * 33333 - 3334) == 4 && owed == 0);
    CHECK(riskybirds_steps_due(&owed, 5 * 33333) == 4 && owed == 0); /* a stall: four, the rest dropped */
    CHECK(riskybirds_steps_due(&owed, INT64_MAX) == 4 && owed == 0);
}

static void test_thirty_steps_a_second_at_any_frame_rate(void) {
    static const int64_t frames_us[] = {4000, 16667, 33333, 40000, 100000};
    for (size_t f = 0; f < sizeof frames_us / sizeof frames_us[0]; f++) {
        int64_t owed = 0, passed = 0;
        uint32_t steps = 0;
        while (passed < 10 * 1000000) {
            steps += riskybirds_steps_due(&owed, frames_us[f]);
            passed += frames_us[f];
        }
        CHECK(steps >= 299u && steps <= 301u);
    }
}

static void tests_of_the_runs_and_the_edges(void) {
    test_a_seed_and_its_steering_give_one_run();
    test_another_seed_or_other_steering_is_another_run();
    test_a_reed_edge_by_edge();
    test_a_swell_edge_by_edge();
    test_what_is_no_hazard_touches_nothing();
    test_a_gust_edge_by_edge();
}

static void tests_of_the_leader_and_the_flock(void) {
    test_steering_and_sinking();
    test_the_wind_pushes_the_leader();
    test_the_leader_lost_ends_the_run();
    test_diving_without_end_ends_in_the_water();
    test_followers_fly_the_leaders_path_later();
    test_a_new_flock_is_in_line();
    test_a_follower_that_touches_is_lost();
    test_a_whole_flock_can_be_lost_at_once();
    test_a_stray_close_by_joins();
    test_a_full_flock_takes_no_more();
}

static void tests_of_the_score_and_the_difficulty(void) {
    test_what_a_step_scores();
    test_the_score_adds_up();
    test_the_haven_scores_nothing();
    test_skimming_gathers_speed_and_counts_twice();
    test_the_difficulty_rises_and_stops();
    test_an_hour_in_the_air_stays_in_bounds();
    test_an_hour_of_scoring_does_not_overflow();
    test_swells_rise_to_their_peak_and_no_further();
    test_a_full_field_takes_nothing_more();
}

static void tests_of_pause_and_the_clock(void) {
    test_pause_changes_nothing();
    test_a_run_that_is_over_is_not_paused();
    test_the_steps_that_are_due();
    test_thirty_steps_a_second_at_any_frame_rate();
}

int main(void) {
    tests_of_the_runs_and_the_edges();
    tests_of_the_leader_and_the_flock();
    tests_of_the_score_and_the_difficulty();
    tests_of_pause_and_the_clock();
    return failures;
}
