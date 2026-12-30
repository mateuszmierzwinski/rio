#include "plumage.h"

#define QUARTER (PLUMAGE_BEAT / 4u)
#define CLIMB_HARDEST 640 /* the change of height a step at which the beat is fastest and the tilt steepest */

/* The wing's four turning points: up, level on the way down, down, level on the way up (drawn back a little). */
static const struct plumage_wing poses[4] = {
    {-1.0f, -7.0f, -4.5f, -15.0f},
    {-2.5f, -1.5f, -8.5f, -2.0f},
    {-1.0f, 5.5f, -4.0f, 12.0f},
    {-3.0f, 0.5f, -8.0f, 1.0f},
};

static float between(float from, float to, float share) {
    return from + (to - from) * share;
}

struct plumage_wing plumage_wing_at(uint32_t phase) {
    uint32_t in_beat = phase % PLUMAGE_BEAT;
    const struct plumage_wing *from = &poses[in_beat / QUARTER], *to = &poses[(in_beat / QUARTER + 1u) % 4u];
    float share = (float)(in_beat % QUARTER) / (float)QUARTER;
    share = share * share * (3.0f - 2.0f * share); /* eased: a wing slows at each turning point */
    return (struct plumage_wing){between(from->elbow_x, to->elbow_x, share), between(from->elbow_y, to->elbow_y, share),
                                 between(from->tip_x, to->tip_x, share), between(from->tip_y, to->tip_y, share)};
}

/* A climb cut to the hardest either way. */
static int32_t bounded(int32_t climb) {
    return climb < -CLIMB_HARDEST ? -CLIMB_HARDEST : (climb > CLIMB_HARDEST ? CLIMB_HARDEST : climb);
}

uint32_t plumage_beat(int32_t climb) {
    int32_t c = bounded(climb);
    if (c <= 0) {
        return PLUMAGE_CRUISE + (uint32_t)(-c) * (PLUMAGE_CLIMB - PLUMAGE_CRUISE) / (uint32_t)CLIMB_HARDEST;
    }
    return PLUMAGE_CRUISE - (uint32_t)c * (PLUMAGE_CRUISE - PLUMAGE_GLIDE) / (uint32_t)CLIMB_HARDEST;
}

int32_t plumage_tilt(int32_t climb) {
    return bounded(climb) * PLUMAGE_TILT_MOST / CLIMB_HARDEST;
}

struct plumage_bird plumage_of_follower(uint32_t index) {
    uint32_t grain = (index + 1u) * 2654435761u;
    return (struct plumage_bird){
        .size = 1.0f + (float)((grain >> 8) % 5u) * 0.04f,
        .ahead = (grain >> 16) % PLUMAGE_BEAT,
        .dusk = (uint8_t)((grain >> 24) % 41u),
    };
}

struct plumage_bird plumage_of_leader(void) {
    return (struct plumage_bird){.size = 1.3f, .ahead = 0, .dusk = 0};
}
