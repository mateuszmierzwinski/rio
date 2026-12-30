/* motes: a mote put in and stepped, each kind's way, a full pool, what makes room again, the fade. */
#include "motes.h"

#include <string.h>

#include "check.h"

#define WATER (270 * 256)

static struct mote a_mote(uint32_t kind, uint32_t life) {
    return (struct mote){.kind = kind, .x = 100 * 256, .y = 100 * 256, .life = life};
}

static void test_a_mote_is_put_in_and_moves(void) {
    static struct motes pool;
    struct mote spray = a_mote(MOTES_SPRAY, 30);
    spray.vx = 256, spray.vy = -512, spray.age = 9; /* an age given is not kept: a new mote is new */
    CHECK(motes_add(&pool, spray) && motes_alive(&pool) == 1u && pool.mote[0].age == 0);
    motes_step(&pool, 512, WATER);
    CHECK(pool.mote[0].x == 100 * 256 + 256 - 512 && pool.mote[0].y < 100 * 256 && pool.mote[0].age == 1u);
}

static void test_what_is_no_mote_is_not_put_in(void) {
    static struct motes pool;
    CHECK(!motes_add(&pool, a_mote(MOTES_NONE, 30)) && !motes_add(&pool, a_mote(MOTES_SPARK, 0)));
    CHECK(motes_alive(&pool) == 0);
}

static void test_spray_falls_back_into_the_water(void) {
    static struct motes pool;
    struct mote spray = a_mote(MOTES_SPRAY, 1000);
    int32_t highest;
    spray.y = WATER - 256, spray.vy = -600;
    (void)motes_add(&pool, spray);
    highest = spray.y;
    for (uint32_t step = 0; step < 200u && motes_alive(&pool) != 0; step++) {
        motes_step(&pool, 0, WATER);
        highest = pool.mote[0].kind != MOTES_NONE && pool.mote[0].y < highest ? pool.mote[0].y : highest;
    }
    CHECK(highest < WATER - 4 * 256 && motes_alive(&pool) == 0);
}

static void test_a_feather_settles_and_is_left_behind_slowly(void) {
    static struct motes pool;
    struct mote feather = a_mote(MOTES_FEATHER, 1000), spark = a_mote(MOTES_SPARK, 1000);
    feather.vx = 400, spark.vy = -400;
    (void)motes_add(&pool, feather), (void)motes_add(&pool, spark);
    for (uint32_t step = 0; step < 60u; step++) {
        motes_step(&pool, 512, WATER);
    }
    CHECK(pool.mote[0].vy > 0 && pool.mote[0].vy <= 160 && pool.mote[0].vx < 20); /* a slow fall, its own push spent */
    CHECK(pool.mote[0].x > pool.mote[1].x); /* the air takes a feather half as fast as anything else */
    CHECK(pool.mote[1].vy > -8 && pool.mote[1].y < 100 * 256); /* a spark rose a little and stopped */
}

static void test_a_full_pool_takes_no_more(void) {
    static struct motes pool;
    struct motes as_it_was;
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        CHECK(motes_add(&pool, a_mote(MOTES_SPARK, 50)));
    }
    as_it_was = pool;
    CHECK(!motes_add(&pool, a_mote(MOTES_SPRAY, 50)) && motes_alive(&pool) == MOTES_MOST);
    CHECK(memcmp(&as_it_was, &pool, sizeof pool) == 0);
}

static void test_a_mote_that_ended_makes_room(void) {
    static struct motes pool;
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        (void)motes_add(&pool, a_mote(MOTES_SPARK, i == 5u ? 2u : 50u));
    }
    motes_step(&pool, 0, WATER), motes_step(&pool, 0, WATER);
    CHECK(motes_alive(&pool) == MOTES_MOST - 1u && pool.mote[5].kind == MOTES_NONE);
    CHECK(motes_add(&pool, a_mote(MOTES_FEATHER, 9)) && pool.mote[5].kind == MOTES_FEATHER && !motes_add(&pool, a_mote(MOTES_FEATHER, 9)));
}

static void test_a_mote_fades_over_its_life(void) {
    struct mote m = a_mote(MOTES_SPARK, 20);
    CHECK(motes_fade(&m) == 255);
    m.age = 10;
    CHECK(motes_fade(&m) > 120 && motes_fade(&m) < 135);
    m.age = 19;
    CHECK(motes_fade(&m) > 0 && motes_fade(&m) < 20);
}

static void test_what_cannot_show_fades_to_nothing(void) {
    struct mote m = a_mote(MOTES_SPARK, 20);
    m.age = 20;
    CHECK(motes_fade(&m) == 0);
    m.age = 4000000000u;
    CHECK(motes_fade(&m) == 0);
    m = a_mote(MOTES_NONE, 20);
    CHECK(motes_fade(&m) == 0);
    m = a_mote(MOTES_SPRAY, 0);
    CHECK(motes_fade(&m) == 0);
}

int main(void) {
    test_a_mote_is_put_in_and_moves();
    test_what_is_no_mote_is_not_put_in();
    test_spray_falls_back_into_the_water();
    test_a_feather_settles_and_is_left_behind_slowly();
    test_a_full_pool_takes_no_more();
    test_a_mote_that_ended_makes_room();
    test_a_mote_fades_over_its_life();
    test_what_cannot_show_fades_to_nothing();
    return failures;
}
