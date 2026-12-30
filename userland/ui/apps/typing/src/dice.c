#include "dice.h"

struct dice dice_seeded(uint32_t seed) {
    return (struct dice){seed != 0 ? seed : 0x2545f491u};
}

uint32_t dice_throw(struct dice *dice, uint32_t sides) {
    uint32_t x = dice->state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    dice->state = x;
    return sides != 0 ? (x >> 8) % sides : 0;
}
