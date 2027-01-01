/* motion: pictures made in code (stage.h) and the moves expected of them: a
 * player who walks in, stands, steps aside, jumps, crouches, stands like a
 * statue and leaves; that nothing is remembered longer than a second; a
 * light that slowly comes up; a thing moving far to one side; a scene that
 * changes whole; and pictures that are no pictures. */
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

/* An empty room for a second; then a player is in the middle of it, swaying as the living do, for two seconds. */
static void a_player_at_rest(uint64_t seed) {
    motion_begin(&kit);
    stage_begin(&stage, seed);
    clock_ms = 1000;
    shown = 0;
    statue = false;
    show(SECOND);
    stage_enter(&stage);
    middle = stage.x;
    show(2 * SECOND);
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

/* The player walks to column `to`, `pace` samples a picture. */
static void walk_to(int32_t to, int32_t pace) {
    while (middle != to) {
        int32_t left = to - middle, step = left > pace ? pace : (left < -pace ? -pace : left);
        middle += step;
        show(1);
    }
}

/* The player's top goes `by` rows (up: negative) in `pictures` pictures, evenly. */
static void lift(int32_t by, uint32_t pictures) {
    int32_t from = stage.top;
    for (uint32_t i = 1; i <= pictures; i++) {
        stage.top = from + by * (int32_t)i / (int32_t)pictures;
        show(1);
    }
}

/* A jump: up `rows` in three pictures, in the air for two, down again in three. */
static void jump(int32_t rows) {
    lift(-rows, 3);
    show(2);
    lift(rows, 3);
}

static void test_an_empty_room_is_nobody(void) {
    motion_begin(&kit);
    stage_begin(&stage, 1);
    clock_ms = 0, shown = 0;
    CHECK(!kit.moves.room_known);
    show(3 * SECOND);
    CHECK(kit.moves.room_known && !kit.moves.present && !kit.moves.ready && kit.moves.jumps == 0 && !kit.moves.crouch);
    CHECK(kit.moves.lean == 0.0f && kit.moves.lively == 0.0f);
    CHECK(outline_count(0, MOTION_W) < 10u); /* a busy wall and a noisy camera are not a player */
    CHECK(motion_body_seen(&kit).mass == 0);
}

static void test_a_player_in_the_middle_is_ready_and_still(void) {
    struct motion_body body;
    a_player_at_rest(2);
    body = motion_body_seen(&kit);
    CHECK(kit.moves.present && kit.moves.ready);
    CHECK(kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch);
    CHECK(body.left >= middle - 16 && body.right <= middle + 16 && body.top >= 29 && body.top <= 33 && body.foot >= 100);
    CHECK(outline_count(0, MOTION_W) > 300u);
    show(10 * SECOND);
    CHECK(kit.moves.present && kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch); /* standing is standing */
}

static void test_nobody_is_asked_to_stand_still_first(void) {
    motion_begin(&kit);
    stage_begin(&stage, 3);
    clock_ms = 0, shown = 0, statue = false;
    show(5);
    stage_enter(&stage);
    middle = stage.x;
    show(3);
    CHECK(kit.moves.present && !kit.moves.ready && kit.moves.lean == 0.0f); /* seen, not yet for long enough */
    for (uint32_t i = 0; i < SECOND / 2u; i++) {
        middle += i % 6u < 3u ? 3 : -3; /* never still */
        show(1);
    }
    CHECK(kit.moves.present && kit.moves.ready);
}

static void test_a_lean_is_mirrored_and_grows_with_the_way(void) {
    a_player_at_rest(4);
    walk_to(middle + 16, 4); /* to the camera's right: the player's own left */
    show(SECOND);
    CHECK(kit.moves.lean < -0.25f && kit.moves.lean > -0.6f);
    walk_to(MOTION_W / 2 + 42, 4); /* a step further */
    show(SECOND);
    CHECK(kit.moves.lean < -0.95f);
    walk_to(MOTION_W / 2 - 20, 4); /* and over to the other side */
    show(SECOND);
    CHECK(kit.moves.lean > 0.3f && kit.moves.lean < 0.7f && kit.moves.jumps == 0);
}

static void test_a_step_is_read_as_a_vector_while_it_is_made(void) {
    int32_t across = 0, stepping;
    a_player_at_rest(5);
    walk_to(middle + 24, 3);
    CHECK(kit.sideways >= 60 && kit.upward < 30 && kit.upward > -30); /* samples a second, to the camera's right */
    CHECK(kit.moves.lean < -0.6f);                /* further than where the body is: where it is going */
    for (int32_t cell = 0; cell < MOTION_CELLS; cell++) {
        across += motion_vector_at(&kit, cell % MOTION_CELLS_ACROSS, cell / MOTION_CELLS_ACROSS).dx;
    }
    CHECK(across < -100); /* as a mirror shows it: to the left */
    stepping = across;
    show(SECOND + 10u);
    across = 0;
    for (int32_t cell = 0; cell < MOTION_CELLS; cell++) {
        across += motion_vector_at(&kit, cell % MOTION_CELLS_ACROSS, cell / MOTION_CELLS_ACROSS).dx;
    }
    CHECK(across > stepping / 4 && across < -stepping / 4 && kit.sideways < 40 && kit.sideways > -40); /* a second later the step is forgotten */
    CHECK(motion_vector_at(&kit, -1, 0).dx == 0 && motion_vector_at(&kit, 0, MOTION_CELLS_DOWN).dy == 0 && motion_vector_at(NULL, 1, 1).dx == 0);
}

static void test_a_jump_is_one_jump(void) {
    a_player_at_rest(6);
    jump(12);
    show(SECOND);
    CHECK(kit.moves.jumps == 1 && !kit.moves.crouch);
    jump(12);
    show(SECOND / 2u);
    CHECK(kit.moves.jumps == 2 && !kit.moves.crouch);
}

static void test_a_quicker_jump_and_one_from_a_crouch_spring_more(void) {
    float small, quick;
    a_player_at_rest(7);
    jump(9);
    small = kit.moves.spring;
    show(SECOND);
    jump(18);
    quick = kit.moves.spring;
    CHECK(kit.moves.jumps == 2 && small < 0.5f && quick > small + 0.3f);
    show(SECOND);
    lift(20, 4);
    show(10);
    CHECK(kit.moves.crouch);
    lift(-29, 6); /* up from the crouch and on */
    CHECK(kit.moves.jumps == 3 && kit.moves.spring > small + 0.3f);
}

static void test_a_slow_stretch_is_no_jump(void) {
    a_player_at_rest(8);
    lift(-10, 30);
    show(SECOND);
    CHECK(kit.moves.jumps == 0);
}

static void test_a_crouch_lasts_while_the_player_is_down_and_no_longer_than_it_is_believed(void) {
    a_player_at_rest(9);
    lift(20, 4);
    show(SECOND);
    CHECK(kit.moves.crouch && kit.moves.jumps == 0);
    lift(-20, 20); /* up again, slowly */
    CHECK(!kit.moves.crouch && kit.moves.jumps == 0);
    lift(20, 4);
    show((uint32_t)(MOTION_CROUCH_MOST_MS / STEP_MS) + SECOND);
    CHECK(!kit.moves.crouch); /* somebody who stays down is taken to stand there */
}

static void test_liveliness_is_low_at_rest_and_high_in_a_dance(void) {
    a_player_at_rest(10);
    show(5);
    CHECK(kit.moves.lively < 0.5f);
    for (uint32_t i = 0; i < SECOND; i++) {
        middle += i % 4u < 2u ? 3 : -3;
        show(1);
    }
    CHECK(kit.moves.lively > 0.7f);
}

static void test_a_player_who_leaves_is_gone_within_a_second(void) {
    a_player_at_rest(11);
    stage.player = false;
    show(5);
    CHECK(kit.moves.present); /* for a moment they are held where they were */
    show(SECOND + 5u);
    CHECK(!kit.moves.present && !kit.moves.ready && kit.moves.lean == 0.0f && motion_body_seen(&kit).mass == 0);
    CHECK(outline_count(0, MOTION_W) < 10u);
}

static void tests_of_the_moves(void) {
    test_an_empty_room_is_nobody();
    test_a_player_in_the_middle_is_ready_and_still();
    test_nobody_is_asked_to_stand_still_first();
    test_a_lean_is_mirrored_and_grows_with_the_way();
    test_a_step_is_read_as_a_vector_while_it_is_made();
    test_a_jump_is_one_jump();
    test_a_quicker_jump_and_one_from_a_crouch_spring_more();
    test_a_slow_stretch_is_no_jump();
    test_a_crouch_lasts_while_the_player_is_down_and_no_longer_than_it_is_believed();
    test_liveliness_is_low_at_rest_and_high_in_a_dance();
    test_a_player_who_leaves_is_gone_within_a_second();
}

static void test_a_statue_is_gone_in_a_second_and_back_with_a_move(void) {
    a_player_at_rest(12);
    walk_to(middle + 30, 3);
    statue = true;
    show(SECOND + 10u);
    CHECK(!kit.moves.present && outline_count(0, MOTION_W) < 10u); /* no ghost of where they stand */
    statue = false;
    middle -= 2;
    show(SECOND / 2u);
    CHECK(kit.moves.present && kit.moves.ready && kit.moves.lean < -0.4f);
}

static void test_the_place_somebody_left_is_not_kept(void) {
    a_player_at_rest(13);
    walk_to(30, 4); /* from the middle to the camera's left */
    show(SECOND + 5u);
    CHECK(outline_count(0, MOTION_W / 2 - 20) < 10u);   /* as a mirror shows it they are at the right */
    CHECK(outline_count(MOTION_W / 2 + 20, MOTION_W) > 200u);
    CHECK(motion_body_seen(&kit).right < 60);
}

static void test_a_thing_that_was_moved_is_forgotten_in_a_second(void) {
    a_player_at_rest(14);
    stage.thing = true, stage.thing_x = 6, stage.thing_y = 90; /* a chair pushed into the picture */
    show(SECOND + 5u);
    CHECK(outline_count(MOTION_W - 20, MOTION_W) < 10u && kit.moves.present && kit.moves.lean == 0.0f);
}

static void test_a_light_that_comes_up_slowly_changes_nothing(void) {
    a_player_at_rest(15);
    for (uint32_t i = 0; i < 40u; i++) {
        stage.light++;
        show(SECOND / 5u);
    }
    CHECK(kit.moves.present && kit.moves.lean == 0.0f && kit.moves.jumps == 0 && !kit.moves.crouch);
    CHECK(outline_count(0, 40) < 10u && outline_count(MOTION_W - 40, MOTION_W) < 10u);
}

static void test_a_light_switched_on_is_nobody_and_no_jump(void) {
    motion_begin(&kit);
    stage_begin(&stage, 16);
    clock_ms = 0, shown = 0;
    show(SECOND);
    stage.light = 60;
    show(SECOND);
    CHECK(!kit.moves.present && outline_count(0, MOTION_W) < 10u);
    a_player_at_rest(16);
    stage.light = 50;
    show(SECOND);
    CHECK(kit.moves.present && kit.moves.jumps == 0 && !kit.moves.crouch && kit.moves.lean == 0.0f);
}

static void test_a_thing_far_to_one_side_is_not_the_player(void) {
    a_player_at_rest(17);
    stage.thing = true, stage.thing_x = 6;
    for (uint32_t i = 0; i < 2u * SECOND; i++) {
        stage.thing_y = 40 + (int32_t)(i % 10u) * 3;
        show(1);
    }
    CHECK(kit.moves.present && kit.moves.lean == 0.0f && kit.moves.jumps == 0 && motion_body_seen(&kit).left > 40);
}

static void test_a_small_thing_alone_is_nobody(void) {
    motion_begin(&kit);
    stage_begin(&stage, 18);
    clock_ms = 0, shown = 0;
    stage.thing = true, stage.thing_x = 70;
    for (uint32_t i = 0; i < 3u * SECOND; i++) {
        stage.thing_y = 60 + (int32_t)(i % 4u) * 2;
        show(1);
    }
    CHECK(!kit.moves.present && kit.moves.jumps == 0);
}

static void test_a_noisy_camera_s_room_is_empty(void) {
    motion_begin(&kit);
    stage_begin(&stage, 19);
    stage.noise = 8;
    clock_ms = 0, shown = 0;
    show(3 * SECOND);
    CHECK(!kit.moves.present && outline_count(0, MOTION_W) < 40u);
}

static void tests_of_what_is_forgotten(void) {
    test_a_statue_is_gone_in_a_second_and_back_with_a_move();
    test_the_place_somebody_left_is_not_kept();
    test_a_thing_that_was_moved_is_forgotten_in_a_second();
    test_a_light_that_comes_up_slowly_changes_nothing();
    test_a_light_switched_on_is_nobody_and_no_jump();
    test_a_thing_far_to_one_side_is_not_the_player();
    test_a_small_thing_alone_is_nobody();
    test_a_noisy_camera_s_room_is_empty();
}

static void test_the_outline_is_a_mirror(void) {
    a_player_at_rest(20);
    walk_to(40, 4); /* at the camera's left: the player's own right */
    show(SECOND + 5u);
    CHECK(outline_count(MOTION_W / 2, MOTION_W) > 300u && outline_count(0, MOTION_W / 2) < 10u);
}

static void test_the_outline_has_no_sample_outside_the_picture(void) {
    a_player_at_rest(21);
    CHECK(!motion_outline_at(kit.outline, -1, 60) && !motion_outline_at(kit.outline, MOTION_W, 60));
    CHECK(!motion_outline_at(kit.outline, 80, -1) && !motion_outline_at(kit.outline, 80, MOTION_H));
    CHECK(!motion_outline_at(NULL, 80, 60));
}

static void test_what_is_no_picture_is_refused_and_changes_nothing(void) {
    static struct motion as_it_was;
    a_player_at_rest(22);
    as_it_was = kit;
    CHECK(!motion_frame(NULL, picture, sizeof picture, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, NULL, sizeof picture, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, 0, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, sizeof picture - 1u, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, sizeof picture + 1u, clock_ms + STEP_MS));
    CHECK(!motion_frame(&kit, picture, sizeof picture, clock_ms - 1)); /* a time before the last picture's */
    CHECK(memcmp(&as_it_was, &kit, sizeof kit) == 0);
    CHECK(motion_frame(&kit, picture, sizeof picture, clock_ms)); /* the same time is no going back */
    CHECK(motion_body_seen(NULL).mass == 0);
}

static void test_a_long_wait_between_pictures_counts_as_a_short_one(void) {
    a_player_at_rest(23);
    statue = true;
    show(2);
    clock_ms += 3600000; /* the program was stopped for an hour */
    show(1);
    CHECK(kit.moves.present && kit.moves.jumps == 0); /* an hour's wait is not a second of nobody, and gives no vectors */
    show(2 * SECOND);
    CHECK(!kit.moves.present);
}

static void tests_of_what_is_given_and_taken(void) {
    test_the_outline_is_a_mirror();
    test_the_outline_has_no_sample_outside_the_picture();
    test_what_is_no_picture_is_refused_and_changes_nothing();
    test_a_long_wait_between_pictures_counts_as_a_short_one();
}

int main(void) {
    tests_of_the_moves();
    tests_of_what_is_forgotten();
    tests_of_what_is_given_and_taken();
    return failures;
}
