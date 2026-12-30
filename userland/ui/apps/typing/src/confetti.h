/* confetti: a brief burst of coloured paper for a passed lesson. A fixed
 * pool of pieces thrown up from one place, pulled down again, gone after a
 * set number of steps. Pure: places are in sixteenths of a pixel. */
#ifndef RIO_TYPING_CONFETTI_H
#define RIO_TYPING_CONFETTI_H

#include <stdbool.h>
#include <stdint.h>

#define CONFETTI_PIECES 48u
#define CONFETTI_STEPS 24u   /* how long a burst lasts */
#define CONFETTI_STEP_MS 70  /* the clock between two steps */
#define CONFETTI_COLOURS 8u

struct confetti_piece {
    int32_t x, y;   /* sixteenths of a pixel */
    int32_t vx, vy; /* a step's move, in the same */
    uint8_t colour; /* below CONFETTI_COLOURS */
    uint8_t size;   /* pixels a side */
};

struct confetti {
    struct confetti_piece piece[CONFETTI_PIECES];
    uint32_t steps_left; /* 0: nothing flies */
};

/* Every piece thrown from (x, y) in pixels, up and to both sides. */
void confetti_burst(struct confetti *c, int32_t x, int32_t y, uint32_t seed);

/* One step on. False when nothing flies (any more). */
bool confetti_step(struct confetti *c);

bool confetti_flies(const struct confetti *c);

#endif
