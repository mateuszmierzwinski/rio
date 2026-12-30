/* riskybirds — the simulation of Risky Birds: RIO's arcade game of a flock
 * crossing the water at dusk.
 *
 * Seen from the side. The player steers the lead bird up and down; the rest
 * of the flock flies the leader's path a little later, in a ragged line
 * behind it. The air moves to the left past them: swells that go on rising
 * as they come, reeds standing in the water, bands of wind that push a bird
 * up or down, and stray birds that join the flock when the leader passes
 * close. Low over the water (skimming) the flock gathers speed and every
 * point counts twice; each bird in the flock multiplies the score; a
 * follower that touches a swell or a reed is lost, and the run is over when
 * the leader touches one, or the water. Left alone the leader sinks slowly.
 * High up, where nothing reaches, the flock rests and scores nothing: points
 * are made only where a bird can be lost, so the risk is the player's to take.
 *
 * No drawing, no files, no clock: one call is one step of a thirtieth of a
 * second, whatever the frame rate. Lengths are whole numbers of 1/256 pixel
 * (RISKYBIRDS_PX), so that a seed and the same steering give the same run on
 * every machine. */
#ifndef RIO_GAMES_RISKYBIRDS_H
#define RIO_GAMES_RISKYBIRDS_H

#include <stdbool.h>
#include <stdint.h>

#include "dice.h"

#define RISKYBIRDS_PX(pixels) ((pixels) * 256)
#define RISKYBIRDS_STEPS_A_SECOND 30
#define RISKYBIRDS_STEP_US 33333 /* a step's time, in microseconds */
#define RISKYBIRDS_STEPS_MOST 4u /* steps made up at once after a stall; what is owed beyond is dropped */

#define RISKYBIRDS_WIDTH RISKYBIRDS_PX(640)  /* the field: x grows to the right, y downwards */
#define RISKYBIRDS_HEIGHT RISKYBIRDS_PX(300)
#define RISKYBIRDS_WATER RISKYBIRDS_PX(270)  /* the water's surface */
#define RISKYBIRDS_CEILING RISKYBIRDS_PX(14) /* no bird flies above this */
#define RISKYBIRDS_HAVEN RISKYBIRDS_PX(100)  /* above this height no hazard reaches, and nothing is scored */
#define RISKYBIRDS_SKIM RISKYBIRDS_PX(205)   /* at or below this height the leader is skimming */
#define RISKYBIRDS_LEADER_X RISKYBIRDS_PX(210)
#define RISKYBIRDS_START_Y RISKYBIRDS_PX(110)
#define RISKYBIRDS_BODY RISKYBIRDS_PX(5)     /* a bird reaches this far below its middle */
#define RISKYBIRDS_SPACING RISKYBIRDS_PX(26) /* from one bird of the flock to the next behind */
#define RISKYBIRDS_STAGGER RISKYBIRDS_PX(7)  /* followers fly this much above and below the path in turn */
#define RISKYBIRDS_DELAY 5u                  /* steps a follower flies behind the bird before it */
#define RISKYBIRDS_TRAIL 64u                 /* the leader's heights remembered: a power of two above 8 x 5 */
#define RISKYBIRDS_FLOCK_START 2u
#define RISKYBIRDS_FLOCK_MOST 8u             /* followers, the leader aside */
#define RISKYBIRDS_REACH RISKYBIRDS_PX(14)   /* a stray this near the leader joins */
#define RISKYBIRDS_BOOST_MOST RISKYBIRDS_PX(2)
#define RISKYBIRDS_SCORE_MOST 999999999u
#define RISKYBIRDS_THINGS 14u

enum riskybirds_kind {
    RISKYBIRDS_NOTHING = 0,
    RISKYBIRDS_WAVE,  /* a swell: a triangle on the water, rising by `rise` a step up to `peak` */
    RISKYBIRDS_REED,  /* a reed: `width` wide, `height` out of the water */
    RISKYBIRDS_GUST,  /* a band of wind from (x, y), `width` by `height`: it pushes the leader by `push` a step */
    RISKYBIRDS_STRAY, /* a bird alone, its middle at (x, y) */
};

/* One thing in the air or on the water. Whole numbers only, with no room
 * between them, so that two runs can be compared byte for byte. */
struct riskybirds_thing {
    int32_t kind;
    int32_t x, y, width, height;
    int32_t peak, rise; /* a swell's */
    int32_t push;       /* a gust's: below 0 lifts, above 0 presses down */
};

struct riskybirds_point {
    int32_t x, y;
};

struct riskybirds {
    struct dice dice;
    uint32_t ticks;      /* steps flown */
    uint32_t score;
    int32_t y, climb;    /* the leader's height, and its change a step (above 0: sinking) */
    int32_t boost;       /* speed gathered by skimming */
    int32_t trail[RISKYBIRDS_TRAIL]; /* the leader's height at step t, at t modulo RISKYBIRDS_TRAIL */
    uint32_t followers;
    uint32_t lost, joined; /* followers lost and strays taken in, over the run */
    uint32_t until_hazard, until_gust, until_stray; /* steps until the next of each comes */
    struct riskybirds_thing thing[RISKYBIRDS_THINGS];
    bool skimming, over, paused;
};

/* A new run from `seed`: the leader and RISKYBIRDS_FLOCK_START followers over empty water. */
void riskybirds_new(struct riskybirds *g, uint64_t seed);

/* One step. `steer` below 0 climbs, above 0 dives, 0 glides (and sinks
 * slowly). Nothing changes while the run is paused or over. */
void riskybirds_step(struct riskybirds *g, int32_t steer);

/* Paused or going on; a run that is over stays over. */
void riskybirds_pause(struct riskybirds *g, bool paused);

/* The difficulty, each from the steps flown and each bounded however long a
 * run lasts: the air's speed a step before any boost (4 pixels rising to 9),
 * the steps between two hazards at the least (60 falling to 18), and the
 * tallest a hazard is made (90 pixels rising to 170: up to RISKYBIRDS_HAVEN
 * and no higher). */
int32_t riskybirds_pace(uint32_t ticks);
uint32_t riskybirds_hazard_gap(uint32_t ticks);
int32_t riskybirds_tallest(uint32_t ticks);

/* The air's speed now: the pace and the boost. */
int32_t riskybirds_speed(const struct riskybirds *g);

/* What a step scores below RISKYBIRDS_HAVEN: a point a whole pixel of speed,
 * times the birds in the flock (the leader and its followers), twice that
 * while skimming. (Above it a step scores nothing.) */
uint32_t riskybirds_gain(int32_t speed, uint32_t followers, bool skimming);

/* The height of a swell's or a reed's top at `x`: the water's surface
 * beside it, and for anything that is neither. A reed's two edges are part
 * of it; a swell is highest in its middle and level with the water at its
 * edges. */
int32_t riskybirds_top_at(const struct riskybirds_thing *t, int32_t x);

/* Whether a bird with its middle at (x, y) touches a swell or a reed: its
 * body reaches the top there or below. */
bool riskybirds_hits(const struct riskybirds_thing *t, int32_t x, int32_t y);

/* Whether a gust's band holds the point (its edges included). */
bool riskybirds_in_gust(const struct riskybirds_thing *t, int32_t x, int32_t y);

/* Where follower `index` (0: just behind the leader) flies: RISKYBIRDS_SPACING
 * further back for each, at the height the leader had RISKYBIRDS_DELAY steps
 * earlier for each, staggered above and below in turn. */
struct riskybirds_point riskybirds_follower(const struct riskybirds *g, uint32_t index);

/* The fixed step's clock: `elapsed_us` more microseconds have passed; how
 * many steps are to be made now. What is left over stays in `*owed_us` for
 * the next call. After a stall no more than RISKYBIRDS_STEPS_MOST are made
 * and the rest is dropped, so the game slows down instead of leaping; time
 * that ran backwards counts as none. */
uint32_t riskybirds_steps_due(int64_t *owed_us, int64_t elapsed_us);

#endif
