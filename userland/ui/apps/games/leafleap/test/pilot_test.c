/* pilot: the player made of rules climbs (it is what -auto plays with, on
 * the board for hours): on many beanstalks it gets well up, it asks only
 * what a player can ask, and whole climbs keep the rules' promises at every
 * step. */
#include "pilot.h"

#include <stdlib.h>

#include "check.h"

#define SEEDS 24u
#define STEPS_A_CLIMB 9000u /* five minutes */

/* What must hold after every step of any climb. */
static void check_the_promises(const struct leafleap *g) {
    const struct leafleap_leaf *on = g->standing > 0 ? leafleap_leaf_numbered(g, (uint32_t)g->standing) : NULL;
    CHECK(g->x >= LEAFLEAP_KIP_HALF && g->x <= LEAFLEAP_WIDTH - LEAFLEAP_KIP_HALF);
    CHECK(g->h >= 0 && g->standing >= -1 && g->standing <= (int32_t)g->highest && g->reached <= g->highest);
    CHECK(abs(g->vx) <= LEAFLEAP_SPEED_MOST && g->vh <= LEAFLEAP_TOSS && g->vh >= -LEAFLEAP_FALL_MOST);
    CHECK(g->standing <= 0 || (on != NULL && g->h == on->h));
    CHECK(leafleap_leaf_numbered(g, g->highest) != NULL && leafleap_leaf_numbered(g, g->highest)->h >= g->foot + LEAFLEAP_HEIGHT);
}

/* One climb by the pilot, to its end or for five minutes: the leaf it reached. */
static uint32_t climb(uint64_t seed) {
    static struct leafleap g;
    struct pilot pilot = {0};
    int32_t foot;
    leafleap_new(&g, seed);
    foot = g.foot;
    for (uint32_t step = 0; step < STEPS_A_CLIMB && !g.over; step++) {
        struct leafleap_input in = pilot_choose(&pilot, &g);
        CHECK(in.lean >= -LEAFLEAP_FULL && in.lean <= LEAFLEAP_FULL && in.spring >= 0 && in.spring <= LEAFLEAP_FULL && !in.crouch);
        leafleap_step(&g, &in);
        check_the_promises(&g);
        CHECK(g.foot >= foot);
        foot = g.foot;
    }
    return g.reached;
}

static void test_the_pilot_climbs_and_the_rules_hold(void) {
    uint32_t well_up = 0, highest = 0;
    for (uint64_t seed = 1; seed <= SEEDS; seed++) {
        uint32_t reached = climb(seed);
        well_up += reached >= 15u ? 1u : 0u;
        highest = reached > highest ? reached : highest;
    }
    CHECK(well_up >= SEEDS * 3u / 4u); /* it falls now and then, as players do */
    CHECK(highest >= 60u);
}

static void test_the_pilot_asks_nothing_when_there_is_no_leaf_to_go_to(void) {
    static struct leafleap g;
    struct pilot pilot = {.aim = 4000u};
    struct leafleap_input in;
    leafleap_new(&g, 5);
    g.standing = -1; /* in the air, aiming at a leaf that is not there */
    in = pilot_choose(&pilot, &g);
    CHECK(in.lean == 0 && !in.jump && in.spring == 0);
}

static void test_the_pilot_hops_under_a_leaf_and_runs_to_one_far_off(void) {
    static struct leafleap g;
    struct pilot pilot = {0};
    struct leafleap_input in;
    leafleap_new(&g, 5);
    g.leaf[1].x = g.x + LEAFLEAP_PX(20);
    in = pilot_choose(&pilot, &g);
    CHECK(pilot.aim == 1 && in.jump && in.lean > 0 && in.spring == 0);
    g.leaf[1].x = g.x - LEAFLEAP_PX(160);
    in = pilot_choose(&pilot, &g);
    CHECK(!in.jump && in.lean == -LEAFLEAP_FULL);
}

int main(void) {
    test_the_pilot_climbs_and_the_rules_hold();
    test_the_pilot_asks_nothing_when_there_is_no_leaf_to_go_to();
    test_the_pilot_hops_under_a_leaf_and_runs_to_one_far_off();
    return failures;
}
