/* motion — a player's moves from a camera's pictures (plan E5.23; Matt,
 * 2026-12-30: "driven by camera so that kids can move ... We can use camera
 * in many games actually to make it fun for kids and move them").
 *
 * This is the kit's pure half: no camera, no file, no clock of its own. It
 * is fed pictures of 160 by 120 luma samples with their times and says
 * where the player leans, when they jump, whether they crouch, how lively
 * they are, whether anybody is there at all, and gives the player's outline
 * for a game to show, so that the player sees what the game sees.
 *
 * How it sees. It first watches the room until nothing has moved in it for
 * MOTION_ROOM_QUIET_MS, and keeps that picture as the room with nobody in
 * it (the ground); a room that is never quiet is taken as it is after
 * MOTION_ROOM_MOST_MS. From then on a sample far from the ground is the
 * player's. The ground follows the picture where nothing is in front of it,
 * so slow changes of the light are followed, and a change of the whole
 * picture's brightness is taken off before samples are judged.
 *
 * What is far from the ground and does not change becomes the ground: after
 * MOTION_ABSORB_FRAMES pictures when nothing moves near it either (a chair
 * that was moved; a player who stands like a statue, who is back with the
 * first move), and after MOTION_ABSORB_NEAR_FRAMES pictures even beside a
 * moving player (the place somebody stood while the room was watched). A
 * living player sways, so they are not taken while they play.
 *
 * The body is the fullest column of the outline and what stands within a
 * body's width of it; a thing moving far to one side is not the player.
 * The lean is where the body's middle is against where it rested, in body
 * widths; a jump is the body's top going up quickly (arms thrown up count:
 * small children jump that way); a crouch is the top dropping. Where the
 * body rests is learned when the player first stands still, and follows
 * slowly after, so a step to one side becomes the new middle in a while.
 *
 * Nothing of a picture is kept but what the next picture is judged by (the
 * ground, the picture before, the outline), all in the caller's struct.
 * There are no settings. */
#ifndef RIO_GAMES_MOTION_H
#define RIO_GAMES_MOTION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MOTION_W 160
#define MOTION_H 120
#define MOTION_PIXELS (MOTION_W * MOTION_H)
#define MOTION_OUTLINE_BYTES (MOTION_PIXELS / 8)

#define MOTION_CELL 8                       /* samples a side of the squares "near" is counted in */
#define MOTION_CELLS_ACROSS (MOTION_W / MOTION_CELL)
#define MOTION_CELLS ((MOTION_W / MOTION_CELL) * (MOTION_H / MOTION_CELL))

#define MOTION_ROOM_QUIET_MS 1500 /* nothing moved for this long: this is the room */
#define MOTION_ROOM_MOST_MS 8000  /* a room never quiet is taken as it is after this long */
#define MOTION_ABSORB_FRAMES 90u  /* pictures unchanged, with nothing moving near, before a sample is the ground: three seconds */
#define MOTION_ABSORB_NEAR_FRAMES 750u /* the same beside something that moves: twenty-five seconds */
#define MOTION_GONE_MS 4000      /* nobody seen this long: nobody is there */
#define MOTION_SETTLE_MS 1000    /* the player stood still this long: that is where they rest */
#define MOTION_SETTLE_MOST_MS 7000 /* a player who never stands still rests where they are after this long */
#define MOTION_GAP_MOST_MS 250   /* a longer wait between two pictures counts as this */

/* What the player does, as of the last picture. */
struct motion_moves {
    bool room_known; /* the room has been watched: before this nobody is seen, and a game asks the player to step aside */
    bool present;   /* somebody is in the picture */
    bool ready;     /* where they rest is known: the moves below mean something */
    float lean;     /* -1 (the player's own left, and left on the screen) to 1; 0 while they stand */
    bool crouch;    /* the body's top is well under where it rests */
    uint32_t jumps; /* jumps read since motion_begin: a game acts when the count goes up */
    float spring;   /* how big the last jump was, 0 to 1: higher, livelier, or from a crouch */
    float lively;   /* how much of the body is moving, 0 to 1 */
};

/* The body as one picture shows it, in the camera's columns and rows. */
struct motion_body {
    int32_t left, right; /* its first and last column */
    int32_t top, foot;   /* its first and last row */
    uint32_t mass;       /* samples of it */
    uint32_t stir;       /* samples in its columns that changed since the picture before */
};

/* Everything the kit remembers. The caller's, about 100 KB; begun with
 * motion_begin. `moves` and `outline` are read after motion_frame. */
struct motion {
    struct motion_moves moves;
    struct motion_body body;               /* as the last picture showed it */
    uint8_t outline[MOTION_OUTLINE_BYTES]; /* a bit a sample, as a mirror shows the player: motion_outline_at */
    uint16_t ground[MOTION_PIXELS];        /* the room, in 256ths of a level */
    uint8_t before[MOTION_PIXELS];         /* the picture before */
    uint8_t still[MOTION_PIXELS];          /* for how long a sample far from the ground has not changed (motion.c: STILL_*) */
    uint8_t fore[MOTION_PIXELS];           /* 1: far from the ground in the last picture */
    uint8_t cell_stir[MOTION_CELLS];       /* samples that changed in each square of MOTION_CELL a side, this picture */
    uint8_t quiet[MOTION_CELLS];           /* pictures since a square last had anything change in it */
    uint8_t hush[MOTION_CELLS];            /* the least of that over a square and the eight around it */
    uint16_t column[MOTION_W];             /* samples far from the ground in each column */
    uint16_t stirred[MOTION_W];            /* samples that changed, in each column */
    uint32_t frames;
    int64_t last_ms;
    int32_t quiet_ms, watching_ms; /* how long the room has been quiet, and watched, before it is known */
    int32_t light, light_step; /* the whole picture's brightness against the ground, and its change in one picture */
    int32_t noise, threshold;  /* the ground's unrest in 256ths of a level, and how far "far" is */
    int32_t stir;              /* levels a sample changes by in one picture to count as moving */
    uint32_t fore_count, rough;
    int32_t seen_ms, unseen_ms, calm_ms, settling_ms, since_crouch_ms;
    int32_t x, top;            /* the body's middle column and top row, smoothed, in 256ths */
    int32_t top_trail[4];      /* the top of the last pictures, for how quickly it moves */
    int32_t rest_x, rest_top, rest_wide, rest_tall; /* the body at rest, in 256ths */
    int32_t lean, lively;      /* in thousandths */
    bool tracked, raised;      /* the smoothed body is being followed; the top is up from a jump not yet come down */
};

/* The kit as before any picture. */
void motion_begin(struct motion *m);

/* One picture: `bytes` must be MOTION_PIXELS luma samples, row by row from
 * the top, as the camera sees (not mirrored), taken at `at_ms` on any clock
 * that only goes forward. False, with nothing changed, for no kit, no
 * picture, another size, or a time before the last picture's. */
bool motion_frame(struct motion *m, const uint8_t *luma, size_t bytes, int64_t at_ms);

/* Whether the outline has the sample at column x, row y, as a mirror shows
 * it: the player's own left is at the left. False outside the picture. */
bool motion_outline_at(const uint8_t *outline, int32_t x, int32_t y);

/* The body in the last picture, for a test or a game that draws a box. A mass of 0 when none was found. */
struct motion_body motion_body_seen(const struct motion *m);

#endif
