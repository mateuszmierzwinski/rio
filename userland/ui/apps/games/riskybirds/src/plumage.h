/* plumage: how a bird of the flock looks at a moment: where its wing is in
 * the beat, how fast it beats for how it climbs, how it tips its bill up or
 * down, and the small differences between one follower and the next.
 *
 * Pure: numbers only. A beat is 256 phases; lengths are pixels of a bird
 * drawn at its own size, x forward (to the right), y downwards. */
#ifndef RIO_GAMES_RISKYBIRDS_PLUMAGE_H
#define RIO_GAMES_RISKYBIRDS_PLUMAGE_H

#include <stdint.h>

#define PLUMAGE_BEAT 256u    /* the phases of one beat of the wings */
#define PLUMAGE_GLIDE 6u     /* phases a step while sinking fast: nearly held still */
#define PLUMAGE_CRUISE 22u   /* phases a step in level flight */
#define PLUMAGE_CLIMB 46u    /* phases a step in the hardest climb */
#define PLUMAGE_TILT_MOST 90 /* the steepest tilt, in 1/256 of a pixel down for a pixel forward */

/* A wing at one moment, from the shoulder: its bend and its tip. */
struct plumage_wing {
    float elbow_x, elbow_y;
    float tip_x, tip_y;
};

/* What makes one bird not quite another. */
struct plumage_bird {
    float size;     /* 1 is the common size */
    uint32_t ahead; /* phases its beat runs ahead of the common one */
    uint8_t dusk;   /* how much darker its body is than the palette's, 0 to 40 */
};

/* The wing at a phase of the beat (any number: it turns every PLUMAGE_BEAT):
 * up at 0, level a quarter on, down at a half, level again at three quarters. */
struct plumage_wing plumage_wing_at(uint32_t phase);

/* The phases a bird's beat moves on in a step in which its height changes
 * by `climb` (1/256 pixel; below 0 is rising): PLUMAGE_CRUISE level, up to
 * PLUMAGE_CLIMB rising, down to PLUMAGE_GLIDE sinking. */
uint32_t plumage_beat(int32_t climb);

/* How a bird tips for the same `climb`: its bill up when rising, down when
 * sinking, never beyond PLUMAGE_TILT_MOST either way. */
int32_t plumage_tilt(int32_t climb);

/* Follower `index` of the flock: always the same bird for the same place. */
struct plumage_bird plumage_of_follower(uint32_t index);

/* The lead bird: a little larger than any follower. */
struct plumage_bird plumage_of_leader(void);

#endif
