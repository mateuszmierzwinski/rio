/* plumage: the wing through its beat, the beat's pace and the tilt for a climb, one follower and the next. */
#include "plumage.h"

#include <stdbool.h>

#include "check.h"

static bool near(float a, float b) {
    return a - b < 0.01f && b - a < 0.01f;
}

static void test_the_wing_goes_up_and_down(void) {
    struct plumage_wing up = plumage_wing_at(0), level = plumage_wing_at(PLUMAGE_BEAT / 4u), down = plumage_wing_at(PLUMAGE_BEAT / 2u);
    CHECK(up.tip_y < -10.0f && down.tip_y > 8.0f);
    CHECK(level.tip_y > -4.0f && level.tip_y < 4.0f && level.tip_x < up.tip_x); /* level, it lies back along the body */
    CHECK(up.elbow_y < 0.0f && up.elbow_y > up.tip_y); /* the bend is between the shoulder and the tip */
    CHECK(down.elbow_y > 0.0f && down.elbow_y < down.tip_y);
}

static void test_the_wing_moves_smoothly(void) {
    for (uint32_t phase = 1; phase <= PLUMAGE_BEAT; phase++) {
        struct plumage_wing before = plumage_wing_at(phase - 1u), now = plumage_wing_at(phase);
        float moved = now.tip_y - before.tip_y;
        CHECK(moved < 1.0f && moved > -1.0f);
    }
}

static void test_the_beat_turns_for_any_phase(void) {
    struct plumage_wing first = plumage_wing_at(40), again = plumage_wing_at(40u + PLUMAGE_BEAT * 1000u), last = plumage_wing_at(UINT32_MAX);
    CHECK(near(first.tip_y, again.tip_y) && near(first.elbow_x, again.elbow_x));
    CHECK(last.tip_y > -16.0f && last.tip_y < 13.0f);
    CHECK(near(plumage_wing_at(PLUMAGE_BEAT).tip_y, plumage_wing_at(0).tip_y));
}

static void test_a_climbing_bird_beats_faster(void) {
    CHECK(plumage_beat(0) == PLUMAGE_CRUISE);
    CHECK(plumage_beat(-320) > PLUMAGE_CRUISE && plumage_beat(-320) < PLUMAGE_CLIMB);
    CHECK(plumage_beat(-640) == PLUMAGE_CLIMB);
    CHECK(plumage_beat(320) < PLUMAGE_CRUISE && plumage_beat(320) > PLUMAGE_GLIDE);
    CHECK(plumage_beat(640) == PLUMAGE_GLIDE);
}

static void test_the_beat_and_the_tilt_are_bounded(void) {
    CHECK(plumage_beat(INT32_MIN) == PLUMAGE_CLIMB && plumage_beat(INT32_MAX) == PLUMAGE_GLIDE);
    CHECK(plumage_tilt(INT32_MIN) == -PLUMAGE_TILT_MOST && plumage_tilt(INT32_MAX) == PLUMAGE_TILT_MOST);
    CHECK(plumage_tilt(0) == 0 && plumage_tilt(-320) == -PLUMAGE_TILT_MOST / 2 && plumage_tilt(320) == PLUMAGE_TILT_MOST / 2);
}

static void test_followers_differ_a_little(void) {
    uint32_t differing = 0;
    for (uint32_t index = 0; index < 8u; index++) {
        struct plumage_bird bird = plumage_of_follower(index), again = plumage_of_follower(index), next = plumage_of_follower(index + 1u);
        CHECK(bird.size >= 1.0f && bird.size < 1.2f && bird.ahead < PLUMAGE_BEAT && bird.dusk <= 40);
        CHECK(near(bird.size, again.size) && bird.ahead == again.ahead && bird.dusk == again.dusk);
        differing += bird.ahead != next.ahead ? 1u : 0u;
    }
    CHECK(differing == 8u);
    CHECK(plumage_of_follower(UINT32_MAX).size < 1.2f);
}

static void test_the_leader_is_the_largest(void) {
    struct plumage_bird leader = plumage_of_leader();
    for (uint32_t index = 0; index < 8u; index++) {
        CHECK(leader.size > plumage_of_follower(index).size);
    }
    CHECK(leader.dusk == 0 && leader.ahead == 0);
}

int main(void) {
    test_the_wing_goes_up_and_down();
    test_the_wing_moves_smoothly();
    test_the_beat_turns_for_any_phase();
    test_a_climbing_bird_beats_faster();
    test_the_beat_and_the_tilt_are_bounded();
    test_followers_differ_a_little();
    test_the_leader_is_the_largest();
    return failures;
}
