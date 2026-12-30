#include "speed.h"

struct speed {
    const char *label;
    float rate;
};

static const struct speed speeds[SPEEDS] = {{"0.25x", 0.25f}, {"0.5x", 0.5f},   {"0.75x", 0.75f}, {"1x (Normal)", 1.0f},
                                            {"1.25x", 1.25f}, {"1.5x", 1.5f}, {"2x", 2.0f}};

float speed_rate(uint32_t index) {
    return index < SPEEDS ? speeds[index].rate : 1.0f;
}

const char *speed_label(uint32_t index) {
    return index < SPEEDS ? speeds[index].label : "";
}
