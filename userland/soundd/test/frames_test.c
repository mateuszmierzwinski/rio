#include "frames.h"

#include <math.h>
#include <stdint.h>

#include "check.h"

static void test_every_s16_value_survives_the_round_trip(void) {
    int16_t in, back;
    float f;
    int bad = 0;
    for (int32_t v = INT16_MIN; v <= INT16_MAX; v++) {
        in = (int16_t)v;
        frames_from_s16(&in, &f, 1);
        frames_to_s16(&f, &back, 1);
        bad += back != in;
    }
    CHECK(bad == 0);
}

static void test_loud_and_broken_samples_are_clamped(void) {
    const float in[] = {1.0f, 1.5f, -1.0f, -7.0f, NAN, INFINITY, -INFINITY, 0.5f};
    int16_t out[8];
    frames_to_s16(in, out, 8);
    CHECK(out[0] == INT16_MAX && out[1] == INT16_MAX);
    CHECK(out[2] == INT16_MIN && out[3] == INT16_MIN);
    CHECK(out[4] == 0);
    CHECK(out[5] == INT16_MAX && out[6] == INT16_MIN);
    CHECK(out[7] == 16384);
}

static void test_mono_becomes_stereo_in_place(void) {
    float buf[6] = {0.1f, 0.2f, 0.3f};
    frames_mono_to_stereo(buf, buf, 3);
    CHECK(buf[0] == 0.1f && buf[1] == 0.1f && buf[2] == 0.2f && buf[3] == 0.2f && buf[4] == 0.3f && buf[5] == 0.3f);
}

int main(void) {
    RUN(test_every_s16_value_survives_the_round_trip);
    RUN(test_loud_and_broken_samples_are_clamped);
    RUN(test_mono_becomes_stereo_in_place);
    return check_failures != 0;
}
