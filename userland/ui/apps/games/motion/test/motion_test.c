/* motion: pictures made in code (stage.h) and the moves expected of them: a
 * player who walks in, stands, leans, steps, jumps, crouches, stands like a
 * statue and leaves; a light that slowly comes up; a thing moving far to one
 * side; a scene that changes whole; and pictures that are no pictures. */
#include "motion.h"

#include <string.h>

#include "check.h"
#include "stage.h"

#define STEP_MS 33
#define SECOND 30u /* pictures */

static struct motion kit;
static struct stage stage;
static uint8_t picture[MOTION_PIXELS];
static int64_t clock_ms;
static int32_t middle; /* where the player stands; they sway one sample about it, as the living do */
static bool statue;    /* the player does not even sway */
static uint32_t shown;

/* So many pictures of the stage given to the kit, a thirtieth of a second apart. */
static void show(uint32_t pictures) {
    for (uint32_t i = 0; i < pictures; i++, shown++) {
        if (stage.player && !statue) {
            stage.x = middle + (int32_t)(shown / 8u % 2u);
        }
        stage_picture(&stage, picture);
        clock_ms += STEP_MS;
        CHECK(motion_frame(&kit, picture, sizeof picture, clock_ms));
    }
}

/* An empty room for a second; then a player walks in to the middle and stands until the kit knows where they rest. */
static void a_player_at_rest(uint64_t seed) {
    motion_begin(&kit);
    stage_begin(&stage, seed);
    clock_ms = 1000;
    shown = 0;
    statue = false;
    show(2 * SECOND);
    stage_enter(&stage);
    middle = stage.x;
    show(5 * SECOND);
}

static uint32_t outline_count(int32_t from_x, int32_t to_x) {
    uint32_t count = 0;
    for (int32_t y = 0; y < MOTION_H; y++) {
        for (int32_t x = from_x; x < to_x; x++) {
            count += motion_outline_at(kit.outline, x, y) ? 1u : 0u;
        }
    }
    return count;
}

static void test_an_empty_room_is_nobody(void) {
    motion_begin(&kit);
    stage_begin(&stage, 1);
    clock_ms = 0, shown = 0;
    show(SECOND);
    CHECK(!kit.moves.room_known); /* not watched for long enough yet */
    show(2 * SECOND);
    CHECK(kit.moves.room_known && !kit.moves.present && !kit.moves.ready && kit.moves.jumps == 0 && !kit.moves.crouch);
    CHECK(kit.moves.lean == 0.0f && kit.moves.lively == 0.0f);
    CHECK(outline_count(0, MOTION_W) < 10u); /* a busy wall and a noisy camera are not a player */
    CHECK(motion_body_seen(&kit).mass == 0);
}

static void test_a_player_who_walks_in_and_stands_is_ready_and_still(void) {
    struct motion_body body;
    a_player_at_rest(2);
    body = motion_body_seen(&kit);
    CHECK(kit.moves.present && kit.moves.ready);
    CHECK(kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch && kit.moves.lively < 0.2f);
    CHECK(body.left >= middle - 16 && body.right <= middle + 16 && body.top >= 29 && body.top <= 31 && body.foot >= 108);
    CHECK(outline_count(0, MOTION_W) > 1500u); /* the head and the body, whole */
    show(10 * SECOND);
    CHECK(kit.moves.present && kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch); /* standing is standing */
}

static void test_the_rest_is_not_known_before_the_player_stood_still(void) {
    motion_begin(&kit);
    stage_begin(&stage, 3);
    clock_ms = 0, shown = 0, statue = false;
    show(2 * SECOND);
    stage_enter(&stage);
    middle = stage.x;
    show(10);
    CHECK(kit.moves.present && !kit.moves.ready && kit.moves.lean == 0.0f);
}

static void test_a_lean_is_mirrored_and_grows_with_the_way(void) {
    float small;
    a_player_at_rest(4);
    middle += 8; /* to the camera's right: the player's own left */
    show(SECOND / 2u);
    small = kit.moves.lean;
    CHECK(small < -0.3f && small > -0.8f);
    middle += 14; /* a step */
    show(SECOND / 2u);
    CHECK(kit.moves.lean < -0.98f);
    middle -= 22 + 9; /* and over to the other side */
    show(SECOND / 2u);
    CHECK(kit.moves.lean > 0.3f && kit.moves.lean < 0.9f && kit.moves.jumps == 0);
}

static void test_a_small_sway_is_no_lean(void) {
    a_player_at_rest(5);
    middle += 1;
    show(SECOND);
    CHECK(kit.moves.lean == 0.0f);
    middle -= 2;
    show(SECOND);
    CHECK(kit.moves.lean == 0.0f);
}

static void test_a_step_aside_becomes_the_middle_in_a_while(void) {
    a_player_at_rest(6);
    middle += 12;
    show(SECOND);
    CHECK(kit.moves.lean < -0.5f);
    show(20 * SECOND);
    CHECK(kit.moves.lean > -0.1f && kit.moves.present && kit.moves.ready);
}

/* The player's top goes up `height` samples in three pictures, stays a moment, and comes down. */
static void jump(int32_t height) {
    int32_t rest = stage.top;
    for (int32_t i = 1; i <= 3; i++) {
        stage.top = rest - height * i / 3;
        show(1);
    }
    show(4);
    stage.top = rest;
    show(SECOND / 2u);
}

static void test_a_jump_is_one_jump(void) {
    a_player_at_rest(7);
    jump(10);
    CHECK(kit.moves.jumps == 1 && kit.moves.spring >= 0.0f && kit.moves.spring < 0.8f);
    jump(12);
    jump(12);
    CHECK(kit.moves.jumps == 3 && !kit.moves.crouch);
}

static void test_a_higher_jump_and_one_from_a_crouch_spring_more(void) {
    float low, high;
    a_player_at_rest(8);
    jump(9);
    low = kit.moves.spring;
    show(2 * SECOND);
    jump(22);
    high = kit.moves.spring;
    CHECK(kit.moves.jumps == 2 && high > low);
    show(2 * SECOND);
    stage.top += 26; /* down */
    show(SECOND / 2u);
    CHECK(kit.moves.crouch);
    stage.top -= 26;
    show(4);
    jump(9);
    CHECK(kit.moves.jumps == 3 && kit.moves.spring > low + 0.3f);
}

static void test_a_slow_stretch_is_no_jump(void) {
    a_player_at_rest(9);
    for (int32_t i = 0; i < 12; i++) {
        stage.top -= 1;
        show(SECOND / 3u);
    }
    CHECK(kit.moves.jumps == 0);
}

static void test_a_crouch_lasts_while_the_player_is_down(void) {
    a_player_at_rest(10);
    stage.top += 26;
    show(SECOND / 2u);
    CHECK(kit.moves.crouch && kit.moves.jumps == 0);
    show(2 * SECOND);
    CHECK(kit.moves.crouch);
    stage.top -= 26;
    show(SECOND / 2u);
    CHECK(!kit.moves.crouch && kit.moves.jumps == 0); /* standing up again is no jump */
}

static void test_liveliness_is_low_at_rest_and_high_in_a_dance(void) {
    a_player_at_rest(11);
    CHECK(kit.moves.lively < 0.2f);
    for (uint32_t i = 0; i < 2u * SECOND; i++) {
        middle += i % 4u < 2u ? 4 : -4;
        stage.top += i % 6u < 3u ? 3 : -3;
        show(1);
    }
    CHECK(kit.moves.lively > 0.5f && kit.moves.lively <= 1.0f);
    show(3 * SECOND);
    CHECK(kit.moves.lively < 0.2f);
}

static void test_a_player_who_leaves_is_gone(void) {
    a_player_at_rest(12);
    middle += 12;
    show(SECOND);
    stage.player = false;
    show(SECOND);
    CHECK(kit.moves.present && kit.moves.lean == 0.0f); /* not seen: no lean; not yet given up */
    show(4 * SECOND);
    CHECK(!kit.moves.present && !kit.moves.ready && !kit.moves.crouch && outline_count(0, MOTION_W) < 10u);
    stage.player = true;
    show(3 * SECOND);
    CHECK(kit.moves.present && kit.moves.ready && kit.moves.lean == 0.0f); /* back: they rest where they now stand */
}

static void test_a_statue_fades_and_is_back_with_a_move(void) {
    a_player_at_rest(13);
    statue = true;
    show(MOTION_ABSORB_FRAMES + SECOND);
    CHECK(outline_count(0, MOTION_W) < 10u); /* unchanged for three seconds: the ground */
    CHECK(kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch);
    statue = false;
    middle += 10;
    show(SECOND / 2u);
    CHECK(kit.moves.present && kit.moves.lean < -0.15f && outline_count(0, MOTION_W) > 200u);
}

static void test_a_player_who_sways_in_one_place_is_not_taken_for_twenty_seconds(void) {
    a_player_at_rest(30);
    show(15 * SECOND);
    CHECK(kit.moves.present && outline_count(0, MOTION_W) > 1500u); /* a statue would be long gone */
    show(15 * SECOND);
    CHECK(outline_count(0, MOTION_W) < 200u); /* past MOTION_ABSORB_NEAR_FRAMES what never changed is the ground */
}

static void test_a_chair_that_was_moved_becomes_the_room(void) {
    a_player_at_rest(31);
    stage.thing = true;
    stage.thing_x = 6, stage.thing_y = 90; /* put down far from the player, and left */
    show(SECOND);
    CHECK(outline_count(MOTION_W - 20, MOTION_W) >= 90u); /* in the mirror it stands at the right */
    show(MOTION_ABSORB_FRAMES + 5u);
    CHECK(outline_count(MOTION_W - 20, MOTION_W) < 5u && kit.moves.present && kit.moves.lean == 0.0f);
}

static void test_a_room_that_is_never_quiet_is_taken_as_it_is(void) {
    motion_begin(&kit);
    stage_begin(&stage, 32);
    clock_ms = 0, shown = 0, statue = false;
    stage_enter(&stage);
    middle = stage.x;
    for (uint32_t i = 0; i < (uint32_t)(MOTION_ROOM_MOST_MS / STEP_MS) - 5u; i++) {
        middle += i % 6u < 3u ? 2 : -2;
        show(1);
        CHECK(!kit.moves.room_known && !kit.moves.present && outline_count(0, MOTION_W) == 0);
    }
    show(10);
    CHECK(kit.moves.room_known);
}

/* Somebody stood in the picture while the room was watched, and plays where
 * they stood: the room has their shape in it. Their leans are still read the
 * right way, weaker, and the place heals when they have been off it. */
static void test_a_player_who_was_in_the_room_when_it_was_watched_still_steers(void) {
    motion_begin(&kit);
    stage_begin(&stage, 33);
    clock_ms = 0, shown = 0, statue = true;
    stage_enter(&stage);
    middle = stage.x;
    show(2 * SECOND);
    CHECK(kit.moves.room_known && !kit.moves.present);
    statue = false;
    for (int32_t i = 0; i < 4; i++) { /* they move about until the kit has them */
        middle += i % 2 == 0 ? 6 : -6;
        show(3 * SECOND);
    }
    CHECK(kit.moves.present && kit.moves.ready);
    middle += 16;
    show(SECOND / 2u);
    CHECK(kit.moves.lean < -0.15f);
    middle -= 32;
    show(SECOND / 2u);
    CHECK(kit.moves.lean > 0.15f);
}

static void test_a_light_that_comes_up_slowly_changes_nothing(void) {
    uint32_t whole;
    a_player_at_rest(14);
    whole = outline_count(0, MOTION_W);
    for (int32_t i = 0; i < 20; i++) {
        stage.light += i < 10 ? 2 : -3; /* up twenty levels in two seconds, then down thirty */
        show(SECOND / 5u);
        CHECK(outline_count(0, MOTION_W) < whole + whole / 5u);
    }
    CHECK(kit.moves.present && kit.moves.ready && kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch);
}

static void test_a_light_in_an_empty_room_is_nobody(void) {
    motion_begin(&kit);
    stage_begin(&stage, 15);
    clock_ms = 0, shown = 0;
    show(SECOND);
    for (int32_t i = 0; i < 40; i++) {
        stage.light += 1;
        show(3);
        CHECK(outline_count(0, MOTION_W) < 10u);
    }
    CHECK(!kit.moves.present);
}

/* A camera in poor light: its noise is four times the stage's own. The room
 * is known as soon as a quiet camera's, nobody is seen in it, and a player
 * who walks in is. */
static void test_a_noisy_camera_s_room_is_still_known_and_empty(void) {
    motion_begin(&kit);
    stage_begin(&stage, 34);
    stage.noise = 12;
    clock_ms = 0, shown = 0, statue = false;
    show(2 * SECOND);
    CHECK(kit.moves.room_known);
    show(4 * SECOND);
    CHECK(!kit.moves.present && outline_count(0, MOTION_W) < 40u);
    stage_enter(&stage);
    middle = stage.x;
    show(4 * SECOND);
    CHECK(kit.moves.present && kit.moves.ready && kit.moves.lean == 0.0f && kit.moves.jumps == 0);
    middle += 12;
    show(SECOND / 2u);
    CHECK(kit.moves.lean < -0.5f);
}

static void test_a_thing_far_to_one_side_is_not_the_player(void) {
    a_player_at_rest(16);
    stage.thing = true;
    stage.thing_y = 50;
    for (uint32_t i = 0; i < 3u * SECOND; i++) {
        stage.thing_x = 4 + (int32_t)(i % 20u); /* back and forth at the picture's left edge */
        show(1);
        CHECK(kit.moves.lean == 0.0f);
    }
    CHECK(kit.moves.jumps == 0 && !kit.moves.crouch && motion_body_seen(&kit).left > 40);
    middle -= 9;
    show(SECOND / 2u);
    CHECK(kit.moves.lean > 0.3f); /* the player still steers */
}

static void test_a_small_thing_alone_is_nobody(void) {
    motion_begin(&kit);
    stage_begin(&stage, 17);
    clock_ms = 0, shown = 0;
    show(SECOND);
    stage.thing = true;
    stage.thing_y = 60;
    for (uint32_t i = 0; i < 3u * SECOND; i++) {
        stage.thing_x = 20 + (int32_t)(i % 30u);
        show(1);
    }
    CHECK(!kit.moves.present && kit.moves.lean == 0.0f && kit.moves.jumps == 0);
}

static void test_a_scene_that_changes_whole_is_learned_again(void) {
    a_player_at_rest(18);
    stage.player = false;
    stage.light = 90; /* far beyond what the ground follows in one picture, and past white for half the wall */
    for (int32_t i = 0; i < MOTION_PIXELS; i++) {
        picture[i] = (uint8_t)(255 - stage_wall(i % MOTION_W, i / MOTION_W));
    }
    clock_ms += STEP_MS;
    CHECK(motion_frame(&kit, picture, sizeof picture, clock_ms));
    CHECK(!kit.moves.present && !kit.moves.ready && outline_count(0, MOTION_W) == 0);
    stage.light = 0;
    show(1); /* and back: whole again */
    CHECK(!kit.moves.present && !kit.moves.room_known && outline_count(0, MOTION_W) == 0);
    show(2 * SECOND);
    CHECK(kit.moves.room_known);
    stage_enter(&stage);
    show(6 * SECOND);
    CHECK(kit.moves.present && kit.moves.ready);
}

static void test_the_outline_is_a_mirror(void) {
    a_player_at_rest(19);
    middle = 40; /* at the camera's left: the player's own right */
    show(SECOND / 3u);
    CHECK(outline_count(MOTION_W / 2, MOTION_W) > 1000u);
    CHECK(motion_outline_at(kit.outline, MOTION_W - 1 - 40, 60) && !motion_outline_at(kit.outline, 40, 60));
}

static void test_the_outline_has_no_sample_outside_the_picture(void) {
    a_player_at_rest(20);
    CHECK(!motion_outline_at(kit.outline, -1, 60) && !motion_outline_at(kit.outline, MOTION_W, 60));
    CHECK(!motion_outline_at(kit.outline, 80, -1) && !motion_outline_at(kit.outline, 80, MOTION_H));
    CHECK(!motion_outline_at(NULL, 80, 60) && motion_outline_at(kit.outline, 80, 60));
}

static void test_what_is_no_picture_is_refused_and_changes_nothing(void) {
    static struct motion as_it_was;
    a_player_at_rest(21);
    as_it_was = kit;
    CHECK(!motion_frame(NULL, picture, sizeof picture, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, NULL, sizeof picture, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, 0, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, sizeof picture - 1u, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, sizeof picture + 1u, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, sizeof picture, clock_ms - 1)); /* a time before the last picture's */
    CHECK(memcmp(&as_it_was, &kit, sizeof kit) == 0);
    CHECK(motion_frame(&kit, picture, sizeof picture, clock_ms)); /* the same time is no going back */
    motion_begin(NULL);
    CHECK(motion_body_seen(NULL).mass == 0);
}

static void test_a_long_wait_between_pictures_counts_as_a_short_one(void) {
    a_player_at_rest(22);
    stage.player = false;
    show(2);
    clock_ms += 3600000; /* the program was stopped for an hour */
    show(1);
    CHECK(kit.moves.present); /* an hour's wait is not four seconds of nobody */
    show(4 * SECOND);
    CHECK(!kit.moves.present);
}

static void test_a_player_who_never_stands_still_is_ready_all_the_same(void) {
    motion_begin(&kit);
    stage_begin(&stage, 23);
    clock_ms = 0, shown = 0, statue = false;
    show(2 * SECOND);
    stage_enter(&stage);
    middle = stage.x;
    for (uint32_t i = 0; i < (uint32_t)(MOTION_SETTLE_MOST_MS / STEP_MS) + SECOND; i++) {
        middle += i % 6u < 3u ? 3 : -3;
        show(1);
    }
    CHECK(kit.moves.present && kit.moves.ready);
}

static void tests_of_the_moves(void) {
    test_an_empty_room_is_nobody();
    test_a_player_who_walks_in_and_stands_is_ready_and_still();
    test_the_rest_is_not_known_before_the_player_stood_still();
    test_a_lean_is_mirrored_and_grows_with_the_way();
    test_a_small_sway_is_no_lean();
    test_a_step_aside_becomes_the_middle_in_a_while();
    test_a_jump_is_one_jump();
    test_a_higher_jump_and_one_from_a_crouch_spring_more();
    test_a_slow_stretch_is_no_jump();
    test_a_crouch_lasts_while_the_player_is_down();
    test_liveliness_is_low_at_rest_and_high_in_a_dance();
    test_a_player_who_leaves_is_gone();
    test_a_player_who_never_stands_still_is_ready_all_the_same();
}

static void tests_of_the_room(void) {
    test_a_statue_fades_and_is_back_with_a_move();
    test_a_player_who_sways_in_one_place_is_not_taken_for_twenty_seconds();
    test_a_chair_that_was_moved_becomes_the_room();
    test_a_room_that_is_never_quiet_is_taken_as_it_is();
    test_a_player_who_was_in_the_room_when_it_was_watched_still_steers();
    test_a_light_that_comes_up_slowly_changes_nothing();
    test_a_light_in_an_empty_room_is_nobody();
    test_a_thing_far_to_one_side_is_not_the_player();
    test_a_small_thing_alone_is_nobody();
    test_a_scene_that_changes_whole_is_learned_again();
    test_a_noisy_camera_s_room_is_still_known_and_empty();
}

static void tests_of_what_is_given_and_taken(void) {
    test_the_outline_is_a_mirror();
    test_the_outline_has_no_sample_outside_the_picture();
    test_what_is_no_picture_is_refused_and_changes_nothing();
    test_a_long_wait_between_pictures_counts_as_a_short_one();
}

int main(void) {
    tests_of_the_moves();
    tests_of_the_room();
    tests_of_what_is_given_and_taken();
    return failures;
}
