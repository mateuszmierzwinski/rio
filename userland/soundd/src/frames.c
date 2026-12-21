#include "frames.h"

#include <math.h>

#define S16_SCALE 32768.0f

void frames_from_s16(const int16_t *in, float *out, size_t count) {
    for (size_t i = 0; i < count; i++) {
        out[i] = (float)in[i] / S16_SCALE;
    }
}

/* One sample, clamped to what 16 bits hold and rounded to the nearest step. */
static int16_t to_s16(float x) {
    float scaled = x * S16_SCALE;
    if (!(scaled > -S16_SCALE)) { /* also NaN: silence rather than a click */
        return scaled != scaled ? 0 : INT16_MIN;
    }
    if (scaled >= S16_SCALE - 1.0f) {
        return INT16_MAX;
    }
    return (int16_t)lrintf(scaled);
}

void frames_to_s16(const float *in, int16_t *out, size_t count) {
    for (size_t i = 0; i < count; i++) {
        out[i] = to_s16(in[i]);
    }
}

void frames_mono_to_stereo(const float *in, float *out, size_t frames) {
    for (size_t i = frames; i-- > 0;) { /* backwards: in and out may share a buffer */
        out[2 * i] = in[i];
        out[2 * i + 1] = in[i];
    }
}
