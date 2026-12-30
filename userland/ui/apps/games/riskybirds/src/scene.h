/* scene: what the picture remembers that the simulation does not: how far
 * the flock has flown (for the scenery's parallax), where each stage began,
 * every bird's place in its wing beat, the motes in the air, a follower
 * falling away after it was lost, a stray on its way into the flock, the
 * dip of the picture at a loss, and the score as it is counted up.
 *
 * It follows the simulation one step at a time and never changes it: the
 * rules are riskybirds.h's alone. Pure: no drawing, no files, no clock. */
#ifndef RIO_GAMES_RISKYBIRDS_SCENE_H
#define RIO_GAMES_RISKYBIRDS_SCENE_H

#include <stdbool.h>
#include <stdint.h>

#include "dice.h"
#include "lore.h"
#include "motes.h"
#include "riskybirds.h"

#define SCENE_BIRDS (RISKYBIRDS_FLOCK_MOST + 1u) /* the leader is bird 0, follower i is bird i + 1 */
#define SCENE_JOIN_STEPS 24u   /* a stray takes this long to reach its place */
#define SCENE_DIP_STEPS 12u    /* the picture's dip after a loss lasts this long */
#define SCENE_SETTLE_STEPS 150u /* after the leader is lost the picture goes on this long: the fall, the card */

/* A bird that was lost, falling to the water. */
struct scene_faller {
    bool falling;
    bool leader;
    int32_t x, y, vy; /* 1/256 pixel */
    uint32_t turn;    /* steps it has fallen */
};

struct scene {
    struct dice chance;    /* the picture's own: never the simulation's */
    uint32_t clock;        /* steps the picture has lived */
    int64_t scroll;        /* 1/256 pixel flown */
    uint32_t stage;
    int64_t begun[LORE_STAGES]; /* the scroll at which each stage began (scenery.h) */
    uint32_t phase[SCENE_BIRDS];
    struct motes motes;
    struct scene_faller faller[SCENE_BIRDS];
    uint32_t joining;      /* steps left of a stray's way into the flock; 0: none */
    struct riskybirds_point joined_at; /* where it was taken in */
    uint32_t dip;          /* steps left of the picture's dip */
    uint32_t shown_score;
    uint32_t settled;      /* steps since the leader was lost */
};

/* A scene for a new flight; `seed` is for the motes' chance only. */
void scene_new(struct scene *s, uint64_t seed);

/* A scene standing in a stage from the start, as the opening's pictures need it. */
void scene_new_in_stage(struct scene *s, uint64_t seed, uint32_t stage);

/* One step of the flight was made: `before` it and `after` it. A flight
 * that is not the one before (its steps went back, or leapt by more than
 * one) starts the scene anew. */
void scene_follow(struct scene *s, const struct riskybirds *before, const struct riskybirds *after);

/* One step of the picture alone, with the flight standing still: after the
 * leader is lost (what falls goes on falling, the score counts up), and in
 * the opening. */
void scene_drift(struct scene *s, const struct riskybirds *run);

/* Whether the picture still moves by itself after the flight's end. */
bool scene_is_settling(const struct scene *s, const struct riskybirds *run);

/* The score to show next when `shown` is on the screen and `actual` is the
 * score: an eighth of the way there and at least one closer, never past it;
 * a score that went down is shown at once. */
uint32_t scene_count_up(uint32_t shown, uint32_t actual);

/* How many pixels the picture is dipped with `left` steps of the dip to go: 3 at the most, 0 at the end. */
int32_t scene_dip_pixels(uint32_t left);

/* Which followers the last step lost, a bit each (bit i: follower i), among
 * the `followers` there were before the hazards took them. */
uint32_t scene_lost_bits(const struct riskybirds *after, uint32_t followers);

/* A point a `share` (0 to 256) of the way from one to another, eased so that it slows as it arrives. */
struct riskybirds_point scene_way(struct riskybirds_point from, struct riskybirds_point to, int32_t share);

#endif
