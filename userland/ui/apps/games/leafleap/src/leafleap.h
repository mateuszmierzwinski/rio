/* leafleap — the rules of Leafleap (plan E5.23; Matt, 2026-12-30: a game of
 * climbing "driven by camera so that kids can move"): RIO's own game of a
 * small quokka, Kip, who hops up a giant beanstalk from leaf to leaf, out
 * of the meadow, through the rain and into the night sky. No drawing, no
 * camera and no files: the world, a step of it, and how it ends.
 *
 * The rules as they are here:
 *  - Kip runs left and right as the player leans (or holds an arrow key) and
 *    hops when the player jumps (or presses Space). A bigger jump (the
 *    player jumped high, was lively, or crouched first) is a higher hop.
 *  - Kip passes up through a leaf and lands on it coming down. The beanstalk
 *    has no end: each leaf is numbered from the meadow, and the number of
 *    the highest one Kip stood on is the climb's height.
 *  - Higher up the leaves are smaller and further apart. Some sway from side
 *    to side and carry Kip along; a flower bud tosses Kip three leaves up; a
 *    dry leaf wilts and drops a moment after Kip lands on it.
 *  - The view follows Kip up and never comes down. From leaf
 *    LEAFLEAP_MIST_FROM on, an evening mist rises from below by itself,
 *    faster the higher the climb.
 *  - The climb is over when Kip falls out of the view. Nothing worse: Kip
 *    floats back to the meadow on a seed's parachute, and the next climb
 *    begins with the next jump.
 *  - Kind to small children: a jump asked a moment before landing is made on
 *    landing, one asked a moment after stepping off a leaf is still made,
 *    a leaf catches Kip a little beyond its edge, the meadow cannot be
 *    fallen from, and nothing presses below leaf LEAFLEAP_MIST_FROM.
 *
 * Lengths are in 256ths of a pixel (LEAFLEAP_PX), heights go up from the
 * meadow, and the world is stepped LEAFLEAP_STEPS_A_SECOND times a second. */
#ifndef RIO_GAMES_LEAFLEAP_H
#define RIO_GAMES_LEAFLEAP_H

#include <stdbool.h>
#include <stdint.h>

#include "dice.h"

#define LEAFLEAP_PX(n) ((n) * 256)
#define LEAFLEAP_STEPS_A_SECOND 30
#define LEAFLEAP_STEP_US 33333  /* a step's time, in microseconds */
#define LEAFLEAP_STEPS_MOST 4u  /* steps made up at once after a stall; what is owed beyond is dropped */

#define LEAFLEAP_WIDTH LEAFLEAP_PX(480) /* the view: x grows to the right, heights upward */
#define LEAFLEAP_HEIGHT LEAFLEAP_PX(560)
#define LEAFLEAP_MEADOW LEAFLEAP_PX(56)  /* the strip of meadow under Kip's feet when a climb begins */
#define LEAFLEAP_LEAVES 16u             /* leaves that are there at once: the view's and a few above */
#define LEAFLEAP_KIP_HALF LEAFLEAP_PX(12) /* half of Kip's width */
#define LEAFLEAP_KIP_TALL LEAFLEAP_PX(34)
#define LEAFLEAP_CATCH LEAFLEAP_PX(10)  /* a leaf holds Kip this far beyond its edge */
#define LEAFLEAP_FULL 256               /* a full lean, a full spring */

#define LEAFLEAP_SPEED_MOST LEAFLEAP_PX(7)   /* a step, running */
#define LEAFLEAP_GRAVITY LEAFLEAP_PX(1)      /* a step, each step */
#define LEAFLEAP_HOP LEAFLEAP_PX(16)         /* a small hop's first step upward: 120 pixels high, and no leaf is more than 108 above the one below */
#define LEAFLEAP_HOP_MOST LEAFLEAP_PX(20)    /* the biggest: 190 pixels */
#define LEAFLEAP_TOSS LEAFLEAP_PX(25)        /* a flower bud's: 300 pixels */
#define LEAFLEAP_FALL_MOST LEAFLEAP_PX(22)   /* the fastest fall */
#define LEAFLEAP_WISH_STEPS 7u    /* a jump asked this long before Kip can jump is still made */
#define LEAFLEAP_GRACE_STEPS 5u   /* and one asked this long after Kip stepped off a leaf */
#define LEAFLEAP_WILT_STEPS 36u   /* a dry leaf holds this long */
#define LEAFLEAP_MIST_FROM 20u    /* the leaf from which the mist rises */
#define LEAFLEAP_SWAY LEAFLEAP_PX(44)       /* a swaying leaf goes this far each way */
#define LEAFLEAP_SWAY_STEPS 120u            /* and there and back in this many steps */

enum leafleap_kind {
    LEAFLEAP_PLAIN,
    LEAFLEAP_SWAYING, /* goes from side to side, and carries Kip */
    LEAFLEAP_BUD,     /* a flower bud: tosses Kip up */
    LEAFLEAP_DRY,     /* wilts LEAFLEAP_WILT_STEPS after Kip lands, and drops */
};

struct leafleap_leaf {
    uint32_t number;  /* from the meadow, the lowest 1; 0: no leaf */
    enum leafleap_kind kind;
    int32_t x, h;     /* its middle, and the height of its top */
    int32_t home;     /* a swaying leaf's middle of its way */
    int32_t half;     /* half its width */
    uint32_t stood;   /* steps Kip has stood on it (a dry leaf counts them) */
    uint32_t fell;    /* the step a dry leaf dropped at; 0 while it holds */
};

/* What the player asks of one step. */
struct leafleap_input {
    int32_t lean;   /* -LEAFLEAP_FULL (left) to LEAFLEAP_FULL */
    bool jump;      /* a jump was asked since the last step */
    int32_t spring; /* how big, 0 to LEAFLEAP_FULL */
    bool crouch;
};

struct leafleap {
    struct dice dice;
    struct leafleap_leaf leaf[LEAFLEAP_LEAVES]; /* leaf `number` is at number % LEAFLEAP_LEAVES while it is there */
    uint32_t highest;  /* the number of the highest leaf grown */
    int32_t x, h;      /* Kip's middle, and the height of the feet */
    int32_t vx, vh;    /* a step's way: to the right, upward */
    int32_t standing;  /* the leaf Kip stands on; 0 the meadow; -1 in the air */
    bool leapt;        /* in the air by a hop or a toss, not by stepping off */
    uint32_t off_steps; /* steps in the air */
    uint32_t wish_steps; /* steps a jump that was asked is still wanted */
    int32_t wish_spring;
    bool crouch;
    int32_t facing;    /* -1 left, 1 right */
    uint32_t reached;  /* the highest leaf stood on: the climb's height */
    uint32_t tossed;   /* the step a bud last tossed Kip at */
    int32_t foot;      /* the height at the view's lower edge */
    uint32_t ticks;    /* steps made */
    bool paused, over;
    uint32_t over_steps; /* steps since the climb ended */
};

/* A new climb: Kip on the meadow, the first leaves grown; the same seed, the same beanstalk. Not paused. */
void leafleap_new(struct leafleap *g, uint64_t seed);

/* Paused, nothing moves. */
void leafleap_pause(struct leafleap *g, bool paused);

/* One step. Nothing while paused; once over, only the count of steps since. */
void leafleap_step(struct leafleap *g, const struct leafleap_input *in);

/* The leaf of a number while it is there; NULL for the meadow (0), a leaf not grown yet and one long left below. */
const struct leafleap_leaf *leafleap_leaf_numbered(const struct leafleap *g, uint32_t number);

/* How the beanstalk gets harder: the way up to leaf `number` from the one below, and half its width, before chance adds a little. */
int32_t leafleap_gap_at(uint32_t number);
int32_t leafleap_half_at(uint32_t number);

/* How fast the mist rises once the climb has reached a leaf: a step's way; 0 below LEAFLEAP_MIST_FROM. */
int32_t leafleap_mist_at(uint32_t reached);

/* The steps the clock owes: `elapsed_us` more passed, `*owed_us` holds what
 * is not yet made into steps. Never more than LEAFLEAP_STEPS_MOST at once (a
 * stall is not played out); time that ran backwards counts as none. */
uint32_t leafleap_steps_due(int64_t *owed_us, int64_t elapsed_us);

#endif
