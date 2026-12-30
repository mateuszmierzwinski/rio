#include "confetti.h"

#include "dice.h"

#define GRAVITY 30 /* sixteenths of a pixel a step, a step */

void confetti_burst(struct confetti *c, int32_t x, int32_t y, uint32_t seed) {
    struct dice dice = dice_seeded(seed);
    for (uint32_t i = 0; i < CONFETTI_PIECES; i++) {
        struct confetti_piece *p = &c->piece[i];
        p->x = x * 16;
        p->y = y * 16;
        p->vx = (int32_t)dice_throw(&dice, 321) - 160;
        p->vy = -(int32_t)(120u + dice_throw(&dice, 200));
        p->colour = (uint8_t)dice_throw(&dice, CONFETTI_COLOURS);
        p->size = (uint8_t)(5u + dice_throw(&dice, 5));
    }
    c->steps_left = CONFETTI_STEPS;
}

bool confetti_step(struct confetti *c) {
    if (c->steps_left == 0) {
        return false;
    }
    for (uint32_t i = 0; i < CONFETTI_PIECES; i++) {
        struct confetti_piece *p = &c->piece[i];
        p->x += p->vx;
        p->y += p->vy;
        p->vy += GRAVITY;
    }
    c->steps_left--;
    return c->steps_left != 0;
}

bool confetti_flies(const struct confetti *c) {
    return c->steps_left != 0;
}
