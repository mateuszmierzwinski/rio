#include "mix.h"

#include <math.h>

void mix_clear(float *acc, size_t count) {
    for (size_t i = 0; i < count; i++) {
        acc[i] = 0.0f;
    }
}

void mix_add(float *acc, const float *src, size_t count, float gain) {
    for (size_t i = 0; i < count; i++) {
        acc[i] += src[i] * gain;
    }
}

float mix_peak(const float *buf, size_t count) {
    float peak = 0.0f;
    for (size_t i = 0; i < count; i++) {
        float m = fabsf(buf[i]);
        peak = m > peak ? m : peak;
    }
    return peak;
}
