/* dice: a seeded source of chance for the practice texts and the confetti.
 * The same seed gives the same throws, so what is made with it is tested.
 * Pure. */
#ifndef RIO_TYPING_DICE_H
#define RIO_TYPING_DICE_H

#include <stdint.h>

struct dice {
    uint32_t state;
};

/* Dice that start from a seed; any seed is good, 0 too. */
struct dice dice_seeded(uint32_t seed);

/* The next throw: a number below `sides`, 0 when there are no sides. */
uint32_t dice_throw(struct dice *dice, uint32_t sides);

#endif
