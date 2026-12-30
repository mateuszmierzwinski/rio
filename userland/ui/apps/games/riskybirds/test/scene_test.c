/* scene: the picture's memory following a flight step by step: the way flown, the stages' marks, the wings, the lost falling, a stray joining, the end, and its small sums. */
#include "scene.h"

#include <string.h>

#include "check.h"
#include "plumage.h"
#include "scenery.h"

#define PX(n) RISKYBIRDS_PX(n)
#define NEVER 0x7fffffffu

/* A flight in which nothing comes by itself, and its scene. */
static void empty_flight(struct riskybirds *run, struct scene *scene) {
    riskybirds_new(run, 1);
    run->until_hazard = run->until_gust = run->until_stray = NEVER;
    scene_new(scene, 1);
}

/* One step of the flight, followed by the scene. */
static void step(struct riskybirds *run, struct scene *scene, int32_t steer) {
    struct riskybirds before = *run;
    riskybirds_step(run, steer);
    scene_follow(scene, &before, run);
}

/* A reed as high as the sky that will stand across `x` once the next step has moved it. */
static struct riskybirds_thing a_reed_reaching(const struct riskybirds *run, int32_t x) {
    return (struct riskybirds_thing){.kind = RISKYBIRDS_REED, .x = x - PX(3) + riskybirds_speed(run), .width = PX(6), .height = PX(260)};
}

static uint32_t falling(const struct scene *scene) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < SCENE_BIRDS; i++) {
        count += scene->faller[i].falling ? 1u : 0u;
    }
    return count;
}

static uint32_t motes_of(const struct scene *scene, uint32_t kind) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        count += scene->motes.mote[i].kind == kind ? 1u : 0u;
    }
    return count;
}

/* ── a flight followed ─────────────────────────────────────────────────── */

static void test_a_new_scene_knows_only_the_first_stage(void) {
    static struct scene scene;
    scene_new(&scene, 9);
    CHECK(scene.begun[0] == SCENERY_ALWAYS && scene.begun[1] == SCENERY_NOT_YET && scene.begun[LORE_STAGES - 1u] == SCENERY_NOT_YET);
    CHECK(scene.scroll == 0 && scene.clock == 0 && scene.stage == 0 && motes_alive(&scene.motes) == 0 && falling(&scene) == 0);
    scene_new_in_stage(&scene, 9, LORE_STORM_FRONT);
    CHECK(scene.stage == LORE_STORM_FRONT && scene.begun[2] == SCENERY_ALWAYS && scene.begun[3] == SCENERY_NOT_YET);
    scene_new_in_stage(&scene, 9, 99);
    CHECK(scene.stage == LORE_STAGES - 1u && scene.begun[LORE_STAGES - 1u] == SCENERY_ALWAYS);
}

static void test_the_scene_keeps_the_way_flown(void) {
    static struct riskybirds run;
    static struct scene scene;
    int64_t flown = 0;
    empty_flight(&run, &scene);
    for (uint32_t i = 0; i < 300u; i++) {
        step(&run, &scene, i % 50u < 20u ? -1 : 0);
        flown += riskybirds_speed(&run);
        CHECK(scene.scroll == flown && scene.clock == run.ticks);
        CHECK(scene.shown_score <= run.score);
    }
    CHECK(!run.over && scene.scroll > PX(1200) && scene.shown_score > 0);
}

static void test_a_flight_standing_still_changes_nothing(void) {
    static struct riskybirds run;
    static struct scene scene, as_it_was;
    empty_flight(&run, &scene);
    step(&run, &scene, 0);
    as_it_was = scene;
    riskybirds_pause(&run, true);
    step(&run, &scene, -1); /* paused: no step was made */
    CHECK(memcmp(&as_it_was, &scene, sizeof scene) == 0);
}

/* Steps that went back, or leapt: another flight, and the scene begins anew with it. */
static void test_time_going_back_or_leaping_starts_the_scene_anew(void) {
    static struct riskybirds run, other;
    static struct scene scene;
    empty_flight(&run, &scene);
    for (uint32_t i = 0; i < 200u; i++) {
        step(&run, &scene, i % 40u < 14u ? -1 : 0);
    }
    riskybirds_new(&other, 2);
    riskybirds_step(&other, 0);
    scene_follow(&scene, &run, &other); /* from step 200 back to step 1 */
    CHECK(scene.scroll == riskybirds_speed(&other) && scene.clock == 1u && scene.stage == 0);
    other.ticks = lore_stage_start(LORE_MOON_ROAD) + 5u;
    scene_follow(&scene, &run, &other); /* a leap forward by thousands of steps */
    CHECK(scene.clock == 1u && scene.stage == LORE_MOON_ROAD && scene.begun[LORE_MOON_ROAD] == scene.scroll);
    CHECK(scene.begun[LORE_OPEN_WATER] == scene.scroll && scene.begun[LORE_MORNING_SHORE] == SCENERY_NOT_YET);
}

static void test_a_stage_is_marked_where_it_began(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    run.ticks = lore_stage_start(LORE_OPEN_WATER) - 2u;
    scene.scroll = PX(5000);
    step(&run, &scene, -1);
    CHECK(scene.stage == LORE_HOME_MARSH && scene.begun[LORE_OPEN_WATER] == SCENERY_NOT_YET);
    step(&run, &scene, -1);
    CHECK(scene.stage == LORE_OPEN_WATER && scene.begun[LORE_OPEN_WATER] == scene.scroll && scene.scroll > PX(5000));
    step(&run, &scene, -1);
    CHECK(scene.begun[LORE_OPEN_WATER] < scene.scroll); /* marked once, where it began */
}

static void test_a_climbing_flock_beats_faster(void) {
    static struct riskybirds run, glide_run;
    static struct scene climbing, gliding;
    empty_flight(&run, &climbing);
    empty_flight(&glide_run, &gliding);
    for (uint32_t i = 0; i < 40u; i++) {
        step(&run, &climbing, i < 20u ? -1 : 1);
        step(&glide_run, &gliding, 0);
    }
    for (uint32_t i = 0; i < 12u; i++) {
        step(&run, &climbing, -1);
        step(&glide_run, &gliding, 0);
    }
    CHECK(climbing.phase[0] > gliding.phase[0]);
    CHECK(gliding.phase[0] <= 52u * PLUMAGE_CRUISE && gliding.phase[0] >= 52u * PLUMAGE_GLIDE);
    CHECK(climbing.phase[SCENE_BIRDS - 1u] > 0); /* every bird of a full flock has its beat, whether it flies yet or not */
}

/* ── the lost, the joined, the end ─────────────────────────────────────── */

static void test_a_lost_follower_falls_from_where_it_was(void) {
    static struct riskybirds run;
    static struct scene scene;
    struct riskybirds_point second;
    empty_flight(&run, &scene);
    for (uint32_t i = 0; i < 30u; i++) {
        step(&run, &scene, i % 2u == 0 ? -1 : 0);
    }
    second = riskybirds_follower(&run, 1);
    run.thing[0] = a_reed_reaching(&run, second.x);
    step(&run, &scene, 0);
    CHECK(run.followers == 1u && run.lost == 1u && falling(&scene) == 1u && scene.dip == SCENE_DIP_STEPS - 1u);
    CHECK(scene.faller[0].x > second.x - PX(12) && scene.faller[0].x < second.x + PX(12) && !scene.faller[0].leader);
    CHECK(motes_of(&scene, MOTES_FEATHER) == 4u);
}

static void test_what_falls_reaches_the_water_in_a_splash(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    scene.faller[3] = (struct scene_faller){.falling = true, .x = PX(100), .y = PX(200)};
    for (uint32_t i = 0; i < 60u && falling(&scene) != 0; i++) {
        step(&run, &scene, i % 2u == 0 ? -1 : 0);
        CHECK(!scene.faller[3].falling || scene.faller[3].y < RISKYBIRDS_WATER);
    }
    CHECK(falling(&scene) == 0 && motes_of(&scene, MOTES_SPRAY) == 9u);
}

static void test_a_stray_taken_in_is_on_its_way(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    run.thing[0] = (struct riskybirds_thing){.kind = RISKYBIRDS_STRAY, .x = RISKYBIRDS_LEADER_X + PX(8), .y = run.y};
    step(&run, &scene, 0);
    CHECK(run.joined == 1u && scene.joining == SCENE_JOIN_STEPS - 1u && motes_of(&scene, MOTES_SPARK) == 7u);
    for (uint32_t i = 0; i < SCENE_JOIN_STEPS + 5u; i++) {
        step(&run, &scene, i % 2u == 0 ? -1 : 0);
    }
    CHECK(scene.joining == 0);
}

static void test_the_leader_lost_falls_and_the_picture_settles(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    run.thing[0] = a_reed_reaching(&run, RISKYBIRDS_LEADER_X);
    step(&run, &scene, 0);
    CHECK(run.over && scene.faller[0].falling && scene.faller[0].leader && scene_is_settling(&scene, &run));
    for (uint32_t i = 0; i < SCENE_SETTLE_STEPS - 1u; i++) {
        scene_drift(&scene, &run);
        CHECK(scene_is_settling(&scene, &run));
    }
    scene_drift(&scene, &run);
    CHECK(!scene_is_settling(&scene, &run) && falling(&scene) == 0 && scene.shown_score == run.score);
    scene_drift(&scene, &run);
    CHECK(scene.settled == SCENE_SETTLE_STEPS); /* it stays settled, however long it is left */
}

static void test_a_flight_going_on_is_not_settling(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    CHECK(!scene_is_settling(&scene, &run));
    scene_drift(&scene, &run); /* the opening's use: the picture lives, the flight stands */
    CHECK(scene.clock == 1u && scene.settled == 0 && scene.scroll == 0 && scene.phase[0] == PLUMAGE_CRUISE);
}

static void test_a_full_pool_and_no_room_to_fall_lose_nothing_else(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        (void)motes_add(&scene.motes, (struct mote){.kind = MOTES_SPARK, .x = PX(5), .y = PX(5), .life = 500});
    }
    for (uint32_t i = 0; i < SCENE_BIRDS; i++) {
        scene.faller[i] = (struct scene_faller){.falling = true, .x = PX(50), .y = PX(20), .vy = -4000};
    }
    run.thing[0] = a_reed_reaching(&run, RISKYBIRDS_LEADER_X);
    step(&run, &scene, 0);
    CHECK(run.over && motes_alive(&scene.motes) == MOTES_MOST && falling(&scene) == SCENE_BIRDS);
    CHECK(!scene.faller[0].leader && scene.dip == SCENE_DIP_STEPS - 1u); /* the leader's fall is not shown; the picture still dips */
}

static void test_a_skimming_leader_throws_up_spray(void) {
    static struct riskybirds run;
    static struct scene scene;
    empty_flight(&run, &scene);
    run.y = RISKYBIRDS_SKIM + PX(20);
    for (uint32_t i = 0; i < 8u; i++) {
        step(&run, &scene, -1);
    }
    CHECK(run.skimming && !run.over && motes_of(&scene, MOTES_SPRAY) >= 3u);
}

/* ── the small sums ────────────────────────────────────────────────────── */

static void test_the_score_counts_up_and_arrives(void) {
    uint32_t shown = 0, steps = 0;
    CHECK(scene_count_up(0, 0) == 0 && scene_count_up(0, 1) == 1 && scene_count_up(0, 8) == 1 && scene_count_up(0, 800) == 100);
    CHECK(scene_count_up(99, 100) == 100 && scene_count_up(100, 100) == 100);
    for (; shown != RISKYBIRDS_SCORE_MOST && steps < SCENE_SETTLE_STEPS; steps++) {
        uint32_t next = scene_count_up(shown, RISKYBIRDS_SCORE_MOST);
        CHECK(next > shown && next <= RISKYBIRDS_SCORE_MOST);
        shown = next;
    }
    CHECK(shown == RISKYBIRDS_SCORE_MOST); /* the highest score there is, counted up before the picture has settled */
}

static void test_a_score_that_went_down_is_shown_at_once(void) {
    CHECK(scene_count_up(5000, 0) == 0 && scene_count_up(5000, 4999) == 4999 && scene_count_up(UINT32_MAX, 7) == 7);
    CHECK(scene_count_up(0, UINT32_MAX) > 0 && scene_count_up(UINT32_MAX - 3u, UINT32_MAX) == UINT32_MAX - 2u);
}

static void test_the_dip_is_small_and_ends(void) {
    CHECK(scene_dip_pixels(0) == 0 && scene_dip_pixels(1) == 1 && scene_dip_pixels(SCENE_DIP_STEPS) == 3);
    CHECK(scene_dip_pixels(SCENE_DIP_STEPS * 100u) == 3 && scene_dip_pixels(UINT32_MAX) == 3);
    for (uint32_t left = 1; left <= SCENE_DIP_STEPS; left++) {
        CHECK(scene_dip_pixels(left) >= scene_dip_pixels(left - 1u));
    }
}

static void test_the_way_to_a_place_slows_as_it_arrives(void) {
    const struct riskybirds_point from = {PX(200), PX(100)}, to = {PX(100), PX(180)};
    struct riskybirds_point start = scene_way(from, to, 0), half = scene_way(from, to, 128), there = scene_way(from, to, 256);
    CHECK(start.x == from.x && start.y == from.y && there.x == to.x && there.y == to.y);
    CHECK(half.x < PX(150) && half.x > to.x && half.y > PX(140) && half.y < to.y); /* past the middle at half time */
    CHECK(scene_way(from, to, -9).x == from.x && scene_way(from, to, 9000).y == to.y);
    CHECK(scene_way(from, from, 77).x == from.x);
}

static void test_which_followers_a_step_lost(void) {
    static struct riskybirds run;
    static struct scene scene;
    struct riskybirds_point first;
    empty_flight(&run, &scene);
    run.followers = 4;
    first = riskybirds_follower(&run, 0);
    CHECK(scene_lost_bits(&run, 4) == 0);
    run.thing[2] = (struct riskybirds_thing){.kind = RISKYBIRDS_REED, .x = first.x - PX(3), .width = PX(6), .height = PX(260)};
    CHECK(scene_lost_bits(&run, 4) == 1u);
    run.thing[3] = (struct riskybirds_thing){.kind = RISKYBIRDS_WAVE, .x = riskybirds_follower(&run, 3).x - PX(40), .width = PX(80), .height = PX(260)};
    CHECK(scene_lost_bits(&run, 4) == 9u && scene_lost_bits(&run, 3) == 1u && scene_lost_bits(&run, 0) == 0);
    CHECK(scene_lost_bits(&run, 4000) == scene_lost_bits(&run, RISKYBIRDS_FLOCK_MOST)); /* never more than a flock */
}

int main(void) {
    test_a_new_scene_knows_only_the_first_stage();
    test_the_scene_keeps_the_way_flown();
    test_a_flight_standing_still_changes_nothing();
    test_time_going_back_or_leaping_starts_the_scene_anew();
    test_a_stage_is_marked_where_it_began();
    test_a_climbing_flock_beats_faster();
    test_a_lost_follower_falls_from_where_it_was();
    test_what_falls_reaches_the_water_in_a_splash();
    test_a_stray_taken_in_is_on_its_way();
    test_the_leader_lost_falls_and_the_picture_settles();
    test_a_flight_going_on_is_not_settling();
    test_a_full_pool_and_no_room_to_fall_lose_nothing_else();
    test_a_skimming_leader_throws_up_spray();
    test_the_score_counts_up_and_arrives();
    test_a_score_that_went_down_is_shown_at_once();
    test_the_dip_is_small_and_ends();
    test_the_way_to_a_place_slows_as_it_arrives();
    test_which_followers_a_step_lost();
    return failures;
}
