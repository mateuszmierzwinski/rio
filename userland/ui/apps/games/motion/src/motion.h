/* motion — a player's moves from a camera's pictures (plan E5.23; Matt,
 * 2026-12-30: "driven by camera so that kids can move ... We can use camera
 * in many games actually to make it fun for kids and move them").
 *
 * This is the kit's pure half: no camera, no file, no clock of its own. It
 * is fed pictures of 160 by 120 luma samples with their times and says
 * where the player is, which way they move, when they jump, whether they
 * crouch, how lively they are, and gives the player's outline and the
 * vectors of their movement for a game to show, so that the player sees
 * what the game sees.
 *
 * How it sees (Matt, 2026-12-31: "the position is hold too long. This makes
 * moving vectors hard to calculate. I would assume this needs like 1 s max
 * frame comparision to draw those vectrors"). It keeps no picture of the
 * room and learns no place of rest. Each picture is compared with the one
 * before it: a sample that changed is warm for MOTION_TRAIL_MS and then
 * forgotten, and each square of MOTION_CELL samples in which something
 * changed is looked for in the picture before (block matching), which gives
 * the vector it moved by. Nothing the kit knows is older than a second.
 *
 * The body is the fullest column of what moved in the last
 * MOTION_FRESH_MS and what stands near it; a thing moving far to one side
 * is not the player, and a small thing is nobody. The lean is where the
 * body's middle is against the picture's middle, pushed on by how fast it
 * moves sideways; a jump is the body's vectors going up quickly (arms
 * thrown up count: small children jump that way); a crouch is the body
 * having gone down and not come up. A player who stands quite still is
 * gone after MOTION_GONE_MS and back with the first move: a game asks
 * nobody to step aside or to stand still first.
 *
 * Nothing of a picture is kept but the picture before and how lately each
 * sample changed, all in the caller's struct. There are no settings. */
#ifndef RIO_GAMES_MOTION_H
#define RIO_GAMES_MOTION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MOTION_W 160
#define MOTION_H 120
#define MOTION_PIXELS (MOTION_W * MOTION_H)
#define MOTION_OUTLINE_BYTES (MOTION_PIXELS / 8)

#define MOTION_CELL 8 /* samples a side of the squares vectors are found for */
#define MOTION_CELLS_ACROSS (MOTION_W / MOTION_CELL)
#define MOTION_CELLS_DOWN (MOTION_H / MOTION_CELL)
#define MOTION_CELLS (MOTION_CELLS_ACROSS * MOTION_CELLS_DOWN)

#define MOTION_TRAIL_MS 1000   /* a sample that changed is part of the outline this long; nothing older is kept */
#define MOTION_FRESH_MS 500    /* what changed this lately is where the body is */
#define MOTION_GONE_MS 1000    /* nothing of a body moved for this long: nobody is there */
#define MOTION_READY_MS 300    /* a body seen this long steers */
#define MOTION_GAP_MOST_MS 250 /* a longer wait between two pictures counts as this, and gives no vectors */
#define MOTION_CROUCH_MOST_MS 3000 /* a crouch is believed this long */

/* What the player does, as of the last picture. */
struct motion_moves {
    bool room_known; /* there is a picture before this one to compare with */
    bool present;   /* somebody moved in the picture within MOTION_GONE_MS */
    bool ready;     /* they have been seen for MOTION_READY_MS: the moves below mean something */
    float lean;     /* -1 (the player's own left, and left on the screen) to 1; 0 near the picture's middle */
    bool crouch;    /* the body went down and has not come up */
    uint32_t jumps; /* jumps read since motion_begin: a game acts when the count goes up */
    float spring;   /* how big the last jump was, 0 to 1: faster, or from a crouch */
    float lively;   /* how much of the body is moving, 0 to 1 */
};

/* The body as the last pictures show it, in the camera's columns and rows. */
struct motion_body {
    int32_t left, right; /* its first and last column */
    int32_t top, foot;   /* its first and last row */
    uint32_t mass;       /* samples of it that changed within MOTION_FRESH_MS */
    uint32_t stir;       /* squares in its box that moved in this picture */
};

/* A square's movement, in samples, as a mirror shows it (right is the screen's right, down is down). */
struct motion_vector {
    int32_t dx, dy;
};

/* Everything the kit remembers. The caller's, about 42 KB; begun with
 * motion_begin. `moves` and `outline` are read after motion_frame. */
struct motion {
    struct motion_moves moves;
    struct motion_body body;               /* as the last picture showed it */
    uint8_t outline[MOTION_OUTLINE_BYTES]; /* a bit a sample, as a mirror shows the player: motion_outline_at */
    uint8_t before[MOTION_PIXELS];         /* the picture before */
    uint8_t warm[MOTION_PIXELS];           /* how much longer a sample is remembered as changed, in 4 ms */
    uint8_t cell_stir[MOTION_CELLS];       /* samples that changed in each square, this picture */
    int8_t vx[MOTION_CELLS], vy[MOTION_CELLS]; /* each square's vector from the picture before to this one, as the camera sees */
    int16_t trail_x[MOTION_CELLS], trail_y[MOTION_CELLS]; /* the vectors of the last second added up, fading, in 16ths */
    uint16_t column[MOTION_W];             /* fresh samples in each column */
    uint32_t frames;
    int64_t last_ms;
    int32_t gap_ms;            /* between the picture before and this one */
    int32_t noise, stir;       /* a sample's usual change from picture to picture in 256ths of a level, and the change that counts as moving */
    uint32_t moving_cells;     /* squares something moved in, this picture */
    int32_t seen_ms, unseen_ms;
    int32_t x, top;            /* the body's middle column and top row, smoothed, in 256ths */
    int32_t sideways, upward;  /* the body's speed in samples a second: to the camera's right, and up */
    int32_t height;            /* how far the body has gone up (down: negative) since it was first seen, in 256ths */
    int32_t height_ms;         /* for how long the height has been away from nought */
    int32_t rise, rise_ms;     /* the run upward in hand, in 256ths, and how long it has lasted */
    int32_t since_crouch_ms, since_jump_ms;
    int32_t lean, lively;      /* in thousandths */
    bool tracked, jumped;      /* a body is being followed; the run upward in hand was counted as a jump */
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

/* The movement of the last second in the square at (across, down) counted
 * as a mirror shows it, in samples; nought outside the picture. For a game
 * that draws the vectors over the outline. */
struct motion_vector motion_vector_at(const struct motion *m, int32_t across, int32_t down);

/* The body in the last picture, for a test or a game that draws a box. A mass of 0 when none was found. */
struct motion_body motion_body_seen(const struct motion *m);

#endif
