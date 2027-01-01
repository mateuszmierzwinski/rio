/* stage: pictures made in code for the kit's tests, as a camera would give
 * them: a room with a busy wall that does not move, the camera's noise, the
 * light, a player in patched clothes (a head on a body) who can be put anywhere, and a
 * small thing that can move far to one side. No picture here ever came from
 * a camera. Host only. */
#ifndef RIO_GAMES_MOTION_TEST_STAGE_H
#define RIO_GAMES_MOTION_TEST_STAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "motion.h"

#define STAGE_NOISE 3 /* the camera's noise in a new stage: this many levels either way */
#define STAGE_THING 10 /* the small thing's side */

struct stage {
    uint64_t chance; /* the noise's source: goes on with every picture */
    int32_t light;   /* added to every sample of the room and the player */
    int32_t noise;   /* levels either way that chance adds to each sample of each picture */
    bool player;
    int32_t x, top;      /* the player's middle column and top row, as the camera sees */
    int32_t wide, tall;  /* the body's */
    bool thing;
    int32_t thing_x, thing_y; /* the small thing's top left */
};

/* An empty room in even light; the same seed, the same noise. */
void stage_begin(struct stage *s, uint64_t seed);

/* A player of a child's size two metres from the camera, in the middle of the room. */
void stage_enter(struct stage *s);

/* The next picture of the stage. */
void stage_picture(struct stage *s, uint8_t luma[MOTION_PIXELS]);

/* The room's wall at a sample, with no noise, light or player. */
uint8_t stage_wall(int32_t x, int32_t y);

#endif
