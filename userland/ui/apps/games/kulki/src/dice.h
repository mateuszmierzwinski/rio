/* dice — a seeded source of chance for a game: the same seed gives the same
 * numbers on every machine, so a game can be played again in a test. Not for
 * secrets. Pure. */
#ifndef RIO_GAMES_DICE_H
#define RIO_GAMES_DICE_H

#include <stdint.h>

struct dice {
    uint64_t state;
};

/* The source started at `seed`; any seed is good, 0 too. */
void dice_seed(struct dice *d, uint64_t seed);

/* The next 32 bits. */
uint32_t dice_next(struct dice *d);

/* A number from 0 up to `below` - 1, each as likely as the others; 0 when
 * `below` is 0. */
uint32_t dice_below(struct dice *d, uint32_t below);

/* A number from `low` to `high`, both included; `low` when `high` is not above it. */
int32_t dice_between(struct dice *d, int32_t low, int32_t high);

#endif
