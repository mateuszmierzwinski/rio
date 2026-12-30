/* motes: the small things that fly off: spray from the water, a feather
 * from a bird that was lost, a spark where a stray joined. A pool of a fixed
 * size: nothing is allocated, a full pool takes no more, and a mote that
 * has lived its time or fallen into the water makes room.
 *
 * Pure: whole numbers of 1/256 pixel, one call a step. */
#ifndef RIO_GAMES_RISKYBIRDS_MOTES_H
#define RIO_GAMES_RISKYBIRDS_MOTES_H

#include <stdbool.h>
#include <stdint.h>

#define MOTES_MOST 48u

enum motes_kind {
    MOTES_NONE = 0,
    MOTES_SPRAY,   /* thrown up, falls back, gone at the water */
    MOTES_FEATHER, /* sinks slowly, swaying, and is left behind */
    MOTES_SPARK,   /* rises a little and fades */
};

struct mote {
    uint32_t kind;
    int32_t x, y;   /* 1/256 pixel */
    int32_t vx, vy; /* a step */
    uint32_t age, life; /* steps lived, and steps it lives at the most */
};

struct motes {
    struct mote mote[MOTES_MOST];
};

/* A mote put into the pool. False, and nothing changed, when the pool is
 * full or the mote is of no kind or has no life. */
bool motes_add(struct motes *pool, struct mote fresh);

/* One step: each mote moves by its speed and by `drift` to the left (the
 * air passing), spray falls faster and faster, a feather settles to a slow
 * fall; one that reaches `water` or its life's end is gone. */
void motes_step(struct motes *pool, int32_t drift, int32_t water);

uint32_t motes_alive(const struct motes *pool);

/* How strongly a mote shows, 0 to 255: whole when new, nothing at its life's end; 0 for one of no kind. */
uint8_t motes_fade(const struct mote *m);

#endif
