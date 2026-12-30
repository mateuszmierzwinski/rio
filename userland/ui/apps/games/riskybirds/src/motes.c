#include "motes.h"

#define SPRAY_FALL 26      /* what a step adds to spray's fall */
#define FEATHER_FALL_MOST 150 /* a feather's fall settles here */
#define FEATHER_DRIFT_PART 2  /* a feather is carried by half the air's drift */

bool motes_add(struct motes *pool, struct mote fresh) {
    if (fresh.kind == MOTES_NONE || fresh.life == 0) {
        return false;
    }
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        if (pool->mote[i].kind == MOTES_NONE) {
            fresh.age = 0;
            pool->mote[i] = fresh;
            return true;
        }
    }
    return false;
}

/* What a step does to a mote's speed, by its kind. */
static void pull(struct mote *m) {
    switch (m->kind) {
    case MOTES_SPRAY:
        m->vy += SPRAY_FALL;
        break;
    case MOTES_FEATHER:
        m->vy += m->vy < FEATHER_FALL_MOST ? 8 : 0;
        m->vx = m->vx * 15 / 16;
        break;
    default:
        m->vy = m->vy * 7 / 8;
        break;
    }
}

static void move(struct mote *m, int32_t drift, int32_t water) {
    pull(m);
    m->x += m->vx - (m->kind == MOTES_FEATHER ? drift / FEATHER_DRIFT_PART : drift);
    m->y += m->vy;
    m->age++;
    if (m->age >= m->life || m->y >= water) {
        m->kind = MOTES_NONE;
    }
}

void motes_step(struct motes *pool, int32_t drift, int32_t water) {
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        if (pool->mote[i].kind != MOTES_NONE) {
            move(&pool->mote[i], drift, water);
        }
    }
}

uint32_t motes_alive(const struct motes *pool) {
    uint32_t alive = 0;
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        alive += pool->mote[i].kind != MOTES_NONE ? 1u : 0u;
    }
    return alive;
}

uint8_t motes_fade(const struct mote *m) {
    if (m->kind == MOTES_NONE || m->life == 0 || m->age >= m->life) {
        return 0;
    }
    return (uint8_t)(255u - m->age * 255u / m->life);
}
