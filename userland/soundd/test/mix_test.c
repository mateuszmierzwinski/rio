#include "mix.h"

#include "check.h"

static void test_streams_add_with_their_gains(void) {
    float acc[4] = {9, 9, 9, 9};
    const float a[4] = {0.5f, -0.5f, 1.0f, 0.0f}, b[4] = {0.5f, 0.5f, 1.0f, -1.0f};
    mix_clear(acc, 4);
    mix_add(acc, a, 4, 1.0f);
    mix_add(acc, b, 4, 0.5f);
    CHECK(acc[0] == 0.75f && acc[1] == -0.25f && acc[2] == 1.5f && acc[3] == -0.5f);
    CHECK(mix_peak(acc, 4) == 1.5f);
}

static void test_nothing_mixed_is_silence(void) {
    float acc[3] = {1, 2, 3};
    mix_clear(acc, 3);
    CHECK(mix_peak(acc, 3) == 0.0f);
    mix_add(acc, acc, 0, 1.0f);
    CHECK(mix_peak(acc, 0) == 0.0f);
}

int main(void) {
    RUN(test_streams_add_with_their_gains);
    RUN(test_nothing_mixed_is_silence);
    return check_failures != 0;
}
