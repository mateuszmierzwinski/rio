#include "adjust.h"

#define BRIGHTNESS_REACH 0.5f /* the most a slider adds or takes */
#define SATURATION_GAIN 2.0f  /* a slider at its top: three times the colour */

int32_t adjust_clamped(int32_t value) {
    return value < -ADJUST_MOST ? -ADJUST_MOST : value > ADJUST_MOST ? ADJUST_MOST : value;
}

/* A slider's value as -1 to 1. */
static float share(int32_t value) {
    return (float)adjust_clamped(value) / (float)ADJUST_MOST;
}

struct adjust_uniform adjust_uniform_of(const struct adjust *a) {
    float saturation = share(a->value[ADJUST_SATURATION]);
    return (struct adjust_uniform){.brightness = BRIGHTNESS_REACH * share(a->value[ADJUST_BRIGHTNESS]),
                                   .contrast = 1.0f + share(a->value[ADJUST_CONTRAST]),
                                   .saturation = 1.0f + (saturation > 0.0f ? SATURATION_GAIN * saturation : saturation)};
}

static float within_one(float v) {
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

void adjust_colour(const struct adjust_uniform *u, float rgb[3]) {
    float lit[3], grey;
    for (int i = 0; i < 3; i++) {
        lit[i] = (rgb[i] - 0.5f) * u->contrast + 0.5f + u->brightness;
    }
    grey = 0.2126f * lit[0] + 0.7152f * lit[1] + 0.0722f * lit[2];
    for (int i = 0; i < 3; i++) {
        rgb[i] = within_one(grey + (lit[i] - grey) * u->saturation);
    }
}
