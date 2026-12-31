/* leafleap: the beanstalk a seed grows, Kip's run and hop, landing on a
 * leaf coming down and passing through it going up, the kindnesses (a jump
 * wished early or late, the leaf's catch, the meadow), the kinds of leaf,
 * the view and the mist, the climb's end, a pause, how it gets harder, and
 * the fixed step's clock. */
#include "leafleap.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define PX(n) LEAFLEAP_PX(n)

static struct leafleap g;
static const struct leafleap_input nothing = {0};
static const struct leafleap_input hop = {.jump = true};
static const struct leafleap_input big_hop = {.jump = true, .spring = LEAFLEAP_FULL};
static const struct leafleap_input left = {.lean = -LEAFLEAP_FULL};
static const struct leafleap_input right = {.lean = LEAFLEAP_FULL};

static void steps(const struct leafleap_input *in, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        leafleap_step(&g, in);
    }
}

/* Leaf `number` made a plain one of half a width `half` at x, where it is; it must be there. */
static struct leafleap_leaf *plain_leaf(uint32_t number, int32_t x, int32_t half) {
    struct leafleap_leaf *leaf = &g.leaf[number % LEAFLEAP_LEAVES];
    CHECK(leaf->number == number);
    leaf->kind = LEAFLEAP_PLAIN;
    leaf->x = leaf->home = x;
    leaf->half = half;
    return leaf;
}

/* A new climb whose first three leaves are plain and stand over the middle, where Kip begins. */
static void a_climb_with_leaves_overhead(void) {
    leafleap_new(&g, 11);
    for (uint32_t number = 1; number <= 3u; number++) {
        (void)plain_leaf(number, LEAFLEAP_WIDTH / 2, PX(60));
    }
}

/* Kip put standing on a leaf. */
static void stand_on(uint32_t number) {
    const struct leafleap_leaf *leaf = leafleap_leaf_numbered(&g, number);
    CHECK(leaf != NULL);
    g.x = leaf->x, g.h = leaf->h, g.vx = g.vh = 0;
    g.standing = (int32_t)number;
    g.leapt = false;
}

/* The highest Kip's feet come in the steps until Kip stands again. */
static int32_t top_of_the_hop(const struct leafleap_input *first) {
    int32_t top = g.h;
    leafleap_step(&g, first);
    for (uint32_t i = 0; i < 200u && g.standing < 0; i++) {
        top = g.h > top ? g.h : top;
        leafleap_step(&g, &nothing);
    }
    return top;
}

static void test_a_new_climb_is_kip_on_the_meadow_under_a_grown_beanstalk(void) {
    leafleap_new(&g, 1);
    CHECK(g.standing == 0 && g.h == 0 && g.x == LEAFLEAP_WIDTH / 2 && !g.over && !g.paused && g.reached == 0);
    CHECK(g.foot == -LEAFLEAP_MEADOW && g.highest >= 7u && g.highest < LEAFLEAP_LEAVES);
    CHECK(leafleap_leaf_numbered(&g, 0) == NULL && leafleap_leaf_numbered(&g, g.highest + 1u) == NULL);
    CHECK(leafleap_leaf_numbered(&g, g.highest)->h >= g.foot + LEAFLEAP_HEIGHT);
}

static void test_every_leaf_can_be_reached_from_the_one_below(void) {
    int32_t below_x = LEAFLEAP_WIDTH / 2, below_h = 0;
    leafleap_new(&g, 2);
    for (uint32_t number = 1; number <= 400u; number++) {
        const struct leafleap_leaf *leaf = leafleap_leaf_numbered(&g, number);
        int32_t sway = leaf != NULL && leaf->kind == LEAFLEAP_SWAYING ? LEAFLEAP_SWAY : 0;
        CHECK(leaf != NULL && leaf->number == number);
        if (leaf == NULL) {
            return;
        }
        CHECK(leaf->h - below_h >= PX(62) && leaf->h - below_h <= PX(108)); /* a small hop goes 120 pixels up */
        CHECK(abs(leaf->home - below_x) <= PX(150) + LEAFLEAP_SWAY);
        CHECK(leaf->home - leaf->half - sway >= 0 && leaf->home + leaf->half + sway <= LEAFLEAP_WIDTH);
        CHECK(leaf->half >= PX(36) && leaf->half <= PX(82) && (number >= 8u || leaf->kind == LEAFLEAP_PLAIN));
        below_x = leaf->home, below_h = leaf->h;
        g.foot = leaf->h; /* the view taken up, so that the next leaves grow */
        leafleap_step(&g, &nothing);
        g.over = false;
    }
}

static void test_a_seed_grows_its_beanstalk_again(void) {
    static struct leafleap other, another;
    uint32_t differing = 0;
    leafleap_new(&g, 77), leafleap_new(&other, 77), leafleap_new(&another, 78);
    CHECK(memcmp(&g, &other, sizeof g) == 0);
    for (uint32_t number = 1; number <= g.highest; number++) {
        differing += leafleap_leaf_numbered(&g, number)->x != leafleap_leaf_numbered(&another, number)->x ? 1u : 0u;
    }
    CHECK(differing >= g.highest - 1u);
}

static void test_kip_runs_as_the_player_leans_and_stops_at_the_sides(void) {
    leafleap_new(&g, 3);
    steps(&right, 3);
    CHECK(g.x > LEAFLEAP_WIDTH / 2 && g.vx > 0 && g.vx < LEAFLEAP_SPEED_MOST && g.facing == 1);
    steps(&right, 20);
    CHECK(g.vx == LEAFLEAP_SPEED_MOST);
    steps(&right, 60);
    CHECK(g.x == LEAFLEAP_WIDTH - LEAFLEAP_KIP_HALF && g.standing == 0);
    steps(&left, 120);
    CHECK(g.x == LEAFLEAP_KIP_HALF && g.facing == -1);
    steps(&nothing, 10);
    CHECK(g.vx == 0 && g.facing == -1); /* no lean: Kip stops, and keeps looking where Kip looked */
}

static void test_a_lean_beyond_full_is_a_full_lean(void) {
    const struct leafleap_input wild = {.lean = 100000}, wilder = {.lean = INT32_MIN + 1};
    leafleap_new(&g, 3);
    steps(&wild, 30);
    CHECK(g.vx == LEAFLEAP_SPEED_MOST);
    steps(&wilder, 60);
    CHECK(g.vx == -LEAFLEAP_SPEED_MOST && g.x >= LEAFLEAP_KIP_HALF);
}

static void test_a_crouch_runs_at_half_the_speed_and_only_on_a_leaf(void) {
    const struct leafleap_input low = {.lean = LEAFLEAP_FULL, .crouch = true};
    leafleap_new(&g, 3);
    steps(&low, 20);
    CHECK(g.crouch && g.vx == LEAFLEAP_SPEED_MOST / 2);
    leafleap_step(&g, &hop);
    leafleap_step(&g, &low);
    CHECK(g.standing < 0 && !g.crouch);
}

static void test_kip_goes_up_through_a_leaf_and_lands_on_it_coming_down(void) {
    const struct leafleap_leaf *first;
    a_climb_with_leaves_overhead();
    first = leafleap_leaf_numbered(&g, 1);
    leafleap_step(&g, &hop);
    CHECK(g.standing < 0 && g.vh > 0 && g.leapt);
    for (uint32_t i = 0; i < 60u && g.standing < 0; i++) {
        bool above = g.h > first->h;
        leafleap_step(&g, &nothing);
        CHECK(g.standing < 0 || above); /* never caught on the way up */
    }
    CHECK(g.standing == 1 && g.h == first->h && g.vh == 0 && g.reached == 1 && !g.leapt);
    steps(&nothing, 30);
    CHECK(g.standing == 1 && g.h == first->h);
}

static void test_a_small_hop_reaches_a_leaf_at_the_widest_gap(void) {
    a_climb_with_leaves_overhead();
    g.leaf[1].h = leafleap_gap_at(100000u) + PX(12); /* the hardest gap, and all that chance may add */
    g.leaf[2].h = g.leaf[1].h + PX(400);
    CHECK(top_of_the_hop(&hop) > g.leaf[1].h && g.standing == 1 && g.h == g.leaf[1].h);
}

static void test_a_bigger_spring_is_a_higher_hop(void) {
    int32_t small, big, middling;
    const struct leafleap_input half = {.jump = true, .spring = LEAFLEAP_FULL / 2}, beyond = {.jump = true, .spring = 5000};
    leafleap_new(&g, 4);
    g.x = LEAFLEAP_KIP_HALF; /* at the side, where no leaf is in the way of this seed's first */
    small = top_of_the_hop(&hop);
    g.x = LEAFLEAP_KIP_HALF, g.h = 0, g.standing = 0;
    middling = top_of_the_hop(&half);
    g.x = LEAFLEAP_KIP_HALF, g.h = 0, g.standing = 0;
    big = top_of_the_hop(&big_hop);
    CHECK(small == PX(120) && big == PX(190) && middling > small && middling < big);
    g.x = LEAFLEAP_KIP_HALF, g.h = 0, g.standing = 0;
    CHECK(top_of_the_hop(&beyond) == big); /* a spring beyond full is a full one */
}

static void test_the_meadow_cannot_be_fallen_from(void) {
    a_climb_with_leaves_overhead();
    (void)top_of_the_hop(&hop);
    CHECK(g.standing == 1);
    steps(&right, 40); /* off the leaf's edge, and down */
    CHECK(g.standing == 0 && g.h == 0 && !g.over && g.reached == 1);
}

static void test_a_leaf_holds_kip_a_little_beyond_its_edge(void) {
    const struct leafleap_leaf *leaf;
    a_climb_with_leaves_overhead();
    stand_on(1);
    leaf = leafleap_leaf_numbered(&g, 1);
    g.x = leaf->x + leaf->half + LEAFLEAP_CATCH;
    leafleap_step(&g, &nothing);
    CHECK(g.standing == 1);
    g.x = leaf->x + leaf->half + LEAFLEAP_CATCH + 1;
    leafleap_step(&g, &nothing);
    CHECK(g.standing == -1 && !g.leapt);
}

static void test_a_jump_asked_just_after_stepping_off_is_still_made(void) {
    const struct leafleap_leaf *leaf;
    a_climb_with_leaves_overhead();
    stand_on(1);
    leaf = leafleap_leaf_numbered(&g, 1);
    g.x = leaf->x + leaf->half + LEAFLEAP_CATCH + 1;
    steps(&nothing, LEAFLEAP_GRACE_STEPS);
    CHECK(g.standing == -1 && g.vh < 0);
    leafleap_step(&g, &hop);
    CHECK(g.vh > PX(10) && g.leapt);
    stand_on(1);
    g.x = leaf->x + leaf->half + LEAFLEAP_CATCH + 1;
    steps(&nothing, LEAFLEAP_GRACE_STEPS + 2u);
    leafleap_step(&g, &hop);
    CHECK(g.vh < 0 && !g.leapt); /* too late: Kip is falling */
}

static void test_there_is_no_second_hop_in_the_air(void) {
    a_climb_with_leaves_overhead();
    leafleap_step(&g, &hop);
    steps(&nothing, LEAFLEAP_WISH_STEPS + 1u);
    leafleap_step(&g, &hop);
    CHECK(g.vh < LEAFLEAP_HOP - PX(5) && g.standing < 0);
}

static void test_a_jump_asked_just_before_landing_is_made_on_landing(void) {
    a_climb_with_leaves_overhead();
    leafleap_step(&g, &hop);
    for (uint32_t i = 0; i < 60u && !(g.vh < 0 && g.h - leafleap_leaf_numbered(&g, 1)->h < PX(20)); i++) {
        leafleap_step(&g, &nothing);
    }
    CHECK(g.standing < 0);
    leafleap_step(&g, &hop); /* a moment before the feet come down on leaf 1 */
    steps(&nothing, 4);
    CHECK(g.reached == 1 && g.standing < 0 && g.vh > 0); /* landed, and off again at once */
    a_climb_with_leaves_overhead();
    leafleap_step(&g, &hop);
    steps(&nothing, 3);
    leafleap_step(&g, &hop); /* far too early */
    steps(&nothing, 60);
    CHECK(g.standing == 1);
}

static void test_a_bud_tosses_kip_up(void) {
    a_climb_with_leaves_overhead();
    g.leaf[1].kind = LEAFLEAP_BUD;
    leafleap_step(&g, &hop);
    for (uint32_t i = 0; i < 60u && g.reached == 0; i++) {
        leafleap_step(&g, &nothing);
    }
    CHECK(g.reached == 1 && g.standing < 0 && g.vh == LEAFLEAP_TOSS && g.tossed == g.ticks && g.leapt);
    steps(&nothing, 10);
    CHECK(g.h > leafleap_leaf_numbered(&g, 1)->h + PX(150));
}

static void test_a_swaying_leaf_carries_kip(void) {
    struct leafleap_leaf *leaf;
    int32_t least, most;
    a_climb_with_leaves_overhead();
    leaf = &g.leaf[1];
    leaf->kind = LEAFLEAP_SWAYING;
    stand_on(1);
    least = most = leaf->x;
    for (uint32_t i = 0; i < LEAFLEAP_SWAY_STEPS; i++) {
        leafleap_step(&g, &nothing);
        CHECK(g.standing == 1 && g.x == leaf->x);
        least = leaf->x < least ? leaf->x : least;
        most = leaf->x > most ? leaf->x : most;
    }
    CHECK(least == leaf->home - LEAFLEAP_SWAY && most == leaf->home + LEAFLEAP_SWAY);
}

static void test_a_dry_leaf_drops_a_moment_after_kip_lands(void) {
    struct leafleap_leaf *leaf;
    a_climb_with_leaves_overhead();
    leaf = &g.leaf[1];
    leaf->kind = LEAFLEAP_DRY;
    stand_on(1);
    steps(&nothing, LEAFLEAP_WILT_STEPS - 1u);
    CHECK(g.standing == 1 && leaf->fell == 0 && leaf->stood == LEAFLEAP_WILT_STEPS - 1u);
    steps(&nothing, 2);
    CHECK(leaf->fell != 0 && g.standing == -1);
    steps(&nothing, 40);
    CHECK(g.standing == 0); /* through where the leaf was, to the meadow */
    leafleap_step(&g, &hop);
    steps(&nothing, 60);
    CHECK(g.standing == 0); /* a dropped leaf holds nobody */
}

static void test_the_view_follows_kip_up_and_never_comes_down(void) {
    int32_t foot;
    a_climb_with_leaves_overhead();
    stand_on(3);
    steps(&nothing, 60);
    foot = g.foot;
    CHECK(foot > -LEAFLEAP_MEADOW && g.h - foot <= LEAFLEAP_HEIGHT * 45 / 100 + PX(4) && g.h - foot >= LEAFLEAP_HEIGHT * 2 / 5);
    stand_on(1);
    steps(&nothing, 30);
    CHECK(g.foot == foot); /* below the mist's leaf nothing rises by itself either */
}

static void test_the_mist_rises_from_its_leaf_on(void) {
    int32_t foot;
    CHECK(leafleap_mist_at(0) == 0 && leafleap_mist_at(LEAFLEAP_MIST_FROM - 1u) == 0);
    CHECK(leafleap_mist_at(LEAFLEAP_MIST_FROM) == PX(1) / 4 && leafleap_mist_at(LEAFLEAP_MIST_FROM + 50u) == PX(3) / 4);
    CHECK(leafleap_mist_at(LEAFLEAP_MIST_FROM + 100u) == leafleap_mist_at(100000u));
    a_climb_with_leaves_overhead();
    stand_on(3);
    steps(&nothing, 60);
    foot = g.foot;
    g.reached = LEAFLEAP_MIST_FROM;
    steps(&nothing, 40);
    CHECK(g.foot == foot + 40 * leafleap_mist_at(LEAFLEAP_MIST_FROM) && !g.over);
}

static void test_the_climb_is_over_when_kip_falls_out_of_the_view(void) {
    uint32_t ticks;
    a_climb_with_leaves_overhead();
    stand_on(7);
    steps(&nothing, 60); /* the view has come up: the meadow is out of it */
    for (uint32_t number = 1; number <= 7u; number++) {
        g.leaf[number].fell = 1; /* nothing under Kip holds */
    }
    for (uint32_t i = 0; i < 200u && !g.over; i++) {
        leafleap_step(&g, &nothing);
    }
    CHECK(g.over && g.h < g.foot && g.h > 0 && g.over_steps == 0);
    ticks = g.ticks;
    steps(&hop, 5);
    CHECK(g.over && g.over_steps == 5 && g.ticks == ticks && g.standing == -1); /* only the count of steps since */
}

static void test_a_pause_stops_everything(void) {
    static struct leafleap as_it_was;
    a_climb_with_leaves_overhead();
    leafleap_step(&g, &hop);
    leafleap_pause(&g, true);
    as_it_was = g;
    steps(&right, 20);
    CHECK(memcmp(&as_it_was, &g, sizeof g) == 0);
    leafleap_pause(&g, false);
    leafleap_step(&g, &nothing);
    CHECK(g.ticks == as_it_was.ticks + 1u);
}

static void test_it_gets_harder_up_to_a_limit(void) {
    for (uint32_t number = 1; number < 300u; number++) {
        CHECK(leafleap_gap_at(number + 1u) >= leafleap_gap_at(number) && leafleap_half_at(number + 1u) <= leafleap_half_at(number));
        CHECK(leafleap_mist_at(number + 1u) >= leafleap_mist_at(number));
    }
    CHECK(leafleap_gap_at(0) == PX(62) && leafleap_gap_at(120) == PX(96) && leafleap_gap_at(4000000000u) == PX(96));
    CHECK(leafleap_half_at(0) == PX(74) && leafleap_half_at(120) == PX(36) && leafleap_half_at(4000000000u) == PX(36));
}

static void test_the_clock_owes_whole_steps(void) {
    int64_t owed = 0;
    CHECK(leafleap_steps_due(&owed, LEAFLEAP_STEP_US - 1) == 0 && owed == LEAFLEAP_STEP_US - 1);
    CHECK(leafleap_steps_due(&owed, 1) == 1 && owed == 0);
    CHECK(leafleap_steps_due(&owed, 2 * LEAFLEAP_STEP_US + 500) == 2 && owed == 500);
    CHECK(leafleap_steps_due(&owed, -900000) == 0 && owed == 500); /* time that ran backwards counts as none */
    CHECK(leafleap_steps_due(&owed, 3600000000) == LEAFLEAP_STEPS_MOST && owed == 0); /* a stall is not played out */
    CHECK(leafleap_steps_due(&owed, 0) == 0 && owed == 0);
}

int main(void) {
    test_a_new_climb_is_kip_on_the_meadow_under_a_grown_beanstalk();
    test_every_leaf_can_be_reached_from_the_one_below();
    test_a_seed_grows_its_beanstalk_again();
    test_kip_runs_as_the_player_leans_and_stops_at_the_sides();
    test_a_lean_beyond_full_is_a_full_lean();
    test_a_crouch_runs_at_half_the_speed_and_only_on_a_leaf();
    test_kip_goes_up_through_a_leaf_and_lands_on_it_coming_down();
    test_a_small_hop_reaches_a_leaf_at_the_widest_gap();
    test_a_bigger_spring_is_a_higher_hop();
    test_the_meadow_cannot_be_fallen_from();
    test_a_leaf_holds_kip_a_little_beyond_its_edge();
    test_a_jump_asked_just_after_stepping_off_is_still_made();
    test_there_is_no_second_hop_in_the_air();
    test_a_jump_asked_just_before_landing_is_made_on_landing();
    test_a_bud_tosses_kip_up();
    test_a_swaying_leaf_carries_kip();
    test_a_dry_leaf_drops_a_moment_after_kip_lands();
    test_the_view_follows_kip_up_and_never_comes_down();
    test_the_mist_rises_from_its_leaf_on();
    test_the_climb_is_over_when_kip_falls_out_of_the_view();
    test_a_pause_stops_everything();
    test_it_gets_harder_up_to_a_limit();
    test_the_clock_owes_whole_steps();
    return failures;
}
