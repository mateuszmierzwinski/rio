/* steer: the keys and the kit's moves made into what a step is asked: the
 * keys always work and win, the camera steers only once the kit knows where
 * the player rests, a jump is one jump, the signs say what is read; and the
 * words the game says about the camera. */
#include "steer.h"

#include <string.h>

#include "check.h"

static const struct motion_moves resting = {.room_known = true, .present = true, .ready = true};

static void test_the_keys_alone_steer(void) {
    struct steer s = {0};
    struct leafleap_input in = steer_step(&s, NULL);
    CHECK(in.lean == 0 && !in.jump && !in.crouch && !s.reading.left && !s.reading.right && !s.reading.jump && !s.reading.crouch);
    s.keys.left = true;
    in = steer_step(&s, NULL);
    CHECK(in.lean == -LEAFLEAP_FULL && s.reading.left && !s.reading.right);
    s.keys.right = true; /* both held: neither */
    CHECK(steer_step(&s, NULL).lean == 0);
    s.keys.left = false;
    CHECK(steer_step(&s, NULL).lean == LEAFLEAP_FULL && s.reading.right);
}

static void test_space_is_one_hop_and_a_big_one_after_down(void) {
    struct steer s = {0};
    struct leafleap_input in;
    s.since_down = 1000;
    s.keys.jump = true;
    in = steer_step(&s, NULL);
    CHECK(in.jump && in.spring == 0 && s.reading.jump && !s.keys.jump);
    CHECK(!steer_step(&s, NULL).jump); /* taken by the step before */
    s.keys.down = true;
    CHECK(steer_step(&s, NULL).crouch && s.reading.crouch);
    s.keys.down = false;
    for (uint32_t i = 1; i < STEER_FROM_A_CROUCH; i++) {
        CHECK(!steer_step(&s, NULL).crouch);
    }
    s.keys.jump = true;
    in = steer_step(&s, NULL);
    CHECK(in.jump && in.spring == LEAFLEAP_FULL);
    (void)steer_step(&s, NULL);
    s.keys.jump = true;
    CHECK(steer_step(&s, NULL).spring == 0); /* too long after the crouch */
}

static void test_the_jump_sign_stays_lit_a_moment(void) {
    struct steer s = {.keys = {.jump = true}};
    (void)steer_step(&s, NULL);
    for (uint32_t i = 1; i < STEER_LIT_STEPS; i++) {
        (void)steer_step(&s, NULL);
        CHECK(s.reading.jump);
    }
    (void)steer_step(&s, NULL);
    CHECK(!s.reading.jump);
}

static void test_the_camera_steers_once_the_kit_is_ready(void) {
    struct steer s = {0};
    struct motion_moves moves = resting;
    moves.lean = -1.0f;
    CHECK(steer_step(&s, &moves).lean == -LEAFLEAP_FULL && s.reading.left);
    moves.lean = 0.5f;
    CHECK(steer_step(&s, &moves).lean == STEER_LEAN_LEAST + (LEAFLEAP_FULL - STEER_LEAN_LEAST) / 2);
    moves.lean = 0.01f; /* the smallest lean the kit reports is seen to do something */
    CHECK(steer_step(&s, &moves).lean >= STEER_LEAN_LEAST);
    moves.lean = 0.0f;
    CHECK(steer_step(&s, &moves).lean == 0);
    moves.lean = 40.0f; /* a lean beyond full is a full one */
    CHECK(steer_step(&s, &moves).lean == LEAFLEAP_FULL);
    moves.crouch = true;
    CHECK(steer_step(&s, &moves).crouch);
    moves.ready = false;
    moves.lean = -1.0f;
    CHECK(steer_step(&s, &moves).lean == 0 && !steer_step(&s, &moves).crouch);
}

static void test_a_held_arrow_wins_over_the_camera(void) {
    struct steer s = {.keys = {.right = true}};
    struct motion_moves moves = resting;
    moves.lean = -1.0f;
    CHECK(steer_step(&s, &moves).lean == LEAFLEAP_FULL);
    s.keys.right = false;
    CHECK(steer_step(&s, &moves).lean == -LEAFLEAP_FULL);
}

static void test_the_camera_s_jumps_are_one_jump_each_look(void) {
    struct steer s = {0};
    struct motion_moves moves = resting;
    struct leafleap_input in;
    moves.jumps = 7; /* counted before the game looked: not a jump now */
    CHECK(!steer_step(&s, &moves).jump);
    moves.jumps = 8, moves.spring = 0.5f;
    in = steer_step(&s, &moves);
    CHECK(in.jump && in.spring == LEAFLEAP_FULL / 2 && s.reading.jump);
    CHECK(!steer_step(&s, &moves).jump);
    moves.jumps = 11; /* three since the last look: one hop */
    CHECK(steer_step(&s, &moves).jump && !steer_step(&s, &moves).jump);
    moves.jumps = 12, moves.ready = false;
    CHECK(!steer_step(&s, &moves).jump); /* the kit does not steer: its count is noted and nothing more */
    moves.ready = true;
    CHECK(!steer_step(&s, &moves).jump);
}

static void test_a_camera_that_went_and_came_back_is_looked_at_anew(void) {
    struct steer s = {0};
    struct motion_moves moves = resting;
    moves.jumps = 5;
    (void)steer_step(&s, &moves);
    (void)steer_step(&s, NULL); /* pulled out */
    moves.jumps = 0;            /* plugged in again: the kit counts from nought */
    CHECK(!steer_step(&s, &moves).jump);
    moves.jumps = 1;
    CHECK(steer_step(&s, &moves).jump);
}

static void test_space_wins_over_a_jump_of_the_camera_in_the_same_step(void) {
    struct steer s = {0};
    struct motion_moves moves = resting;
    struct leafleap_input in;
    (void)steer_step(&s, &moves);
    moves.jumps = 1, moves.spring = 1.0f;
    s.since_down = 1000;
    s.keys.jump = true;
    in = steer_step(&s, &moves);
    CHECK(in.jump && in.spring == 0);
}

static void test_the_words_say_what_the_camera_needs(void) {
    struct motion_camera_view view = {.state = MOTION_CAMERA_ON};
    char words[STEER_WORDS];
    steer_words(&view, words);
    CHECK(strstr(words, "Step out of the picture") != NULL);
    view.moves.room_known = true;
    steer_words(&view, words);
    CHECK(strcmp(words, "Stand where you can see yourself, or play with the keys.") == 0);
    view.moves.present = true;
    steer_words(&view, words);
    CHECK(strstr(words, "Stand still") != NULL);
    view.moves.ready = true;
    steer_words(&view, words);
    CHECK(words[0] == '\0');
}

static void test_the_words_say_why_there_is_no_camera_and_that_the_keys_play(void) {
    struct motion_camera_view view = {.state = MOTION_CAMERA_OFF};
    char words[STEER_WORDS + 4];
    memset(words, '#', sizeof words);
    steer_words(&view, words);
    CHECK(strcmp(words, "The arrow keys run, Space jumps.") == 0);
    for (uint32_t state = MOTION_CAMERA_NONE; state <= MOTION_CAMERA_UNFIT; state++) {
        view.state = (enum motion_camera_state)state;
        steer_words(&view, words);
        CHECK(strstr(words, motion_camera_words(view.state)) == words && strstr(words, "The arrow keys run, Space jumps.") != NULL);
        CHECK(strlen(words) < STEER_WORDS && words[STEER_WORDS] == '#');
    }
}

int main(void) {
    test_the_keys_alone_steer();
    test_space_is_one_hop_and_a_big_one_after_down();
    test_the_jump_sign_stays_lit_a_moment();
    test_the_camera_steers_once_the_kit_is_ready();
    test_a_held_arrow_wins_over_the_camera();
    test_the_camera_s_jumps_are_one_jump_each_look();
    test_a_camera_that_went_and_came_back_is_looked_at_anew();
    test_space_wins_over_a_jump_of_the_camera_in_the_same_step();
    test_the_words_say_what_the_camera_needs();
    test_the_words_say_why_there_is_no_camera_and_that_the_keys_play();
    return failures;
}
