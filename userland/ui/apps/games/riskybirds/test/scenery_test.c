/* scenery: the seed's numbers, a layer's pace, which stage a place belongs to, the thing in a cell, the wave, the stars. */
#include "scenery.h"

#include <stdbool.h>

#include "check.h"

#define FIELD 640
#define PX(n) ((int64_t)(n) * 256)

static void test_the_same_three_give_the_same_number(void) {
    uint32_t differing = 0;
    CHECK(scenery_hash(1, 2, 3) == scenery_hash(1, 2, 3));
    for (uint32_t i = 0; i < 64u; i++) {
        differing += scenery_hash(SCENERY_SEED, 0, i) != scenery_hash(SCENERY_SEED, 0, i + 1u) ? 1u : 0u;
        differing += scenery_hash(SCENERY_SEED, i, 0) != scenery_hash(SCENERY_SEED + 1u, i, 0) ? 1u : 0u;
    }
    CHECK(differing == 128u);
}

/* The one sea: its seed's numbers written down, so that a change to the scenery's making is seen. */
static void test_the_seed_pins_the_sea(void) {
    struct scenery_item hill = scenery_item_at(SCENERY_SEED, SCENERY_FAR, 3, LORE_HOME_MARSH);
    struct scenery_item light = scenery_item_at(SCENERY_SEED, SCENERY_FAR, 5, LORE_MOON_ROAD);
    int32_t x, y;
    uint8_t bright;
    CHECK(scenery_hash(1, 2, 3) == 0x7510de5du && scenery_hash(SCENERY_SEED, 0, 0) == 0xcc95f32bu);
    CHECK(hill.kind == SCENERY_HILL && hill.at == 0 && hill.width == 249 && hill.height == 44 && hill.grain == 0xe58615d2u);
    CHECK(light.kind == SCENERY_LIGHTHOUSE && light.at == 101 && light.width == 71 && light.height == 43);
    scenery_star(SCENERY_SEED, 0, 640, 230, &x, &y, &bright);
    CHECK(x == 169 && y == 173 && bright == 166);
}

static void test_far_things_move_slower(void) {
    int64_t flown = PX(4800);
    CHECK(scenery_parallax(SCENERY_FAR, flown) == 600 && scenery_parallax(SCENERY_CLOUDS, flown) == 960);
    CHECK(scenery_parallax(SCENERY_MID, flown) == 1600 && scenery_parallax(SCENERY_FRONT, flown) == 7200);
    CHECK(scenery_parallax(SCENERY_FAR, PX(7)) == 0 && scenery_parallax(SCENERY_FAR, PX(8)) == 1);
    for (int64_t at = 0; at < 2000; at += 7) {
        CHECK(scenery_parallax(SCENERY_MID, PX(at + 7)) >= scenery_parallax(SCENERY_MID, PX(at)));
    }
}

static void test_a_flight_that_has_not_moved_has_no_parallax(void) {
    CHECK(scenery_parallax(SCENERY_FRONT, 0) == 0 && scenery_parallax(SCENERY_FRONT, -PX(900)) == 0);
    CHECK(scenery_parallax(SCENERY_MID, INT64_MIN) == 0);
    CHECK(scenery_parallax(99, PX(300)) == scenery_parallax(SCENERY_LAYERS - 1u, PX(300))); /* no such layer: the nearest */
    CHECK(scenery_parallax(SCENERY_FAR, PX(40000000000)) == 5000000000); /* an hour and far more: no overflow */
    CHECK(scenery_cell_width(SCENERY_FAR) > 0 && scenery_cell_width(99) == scenery_cell_width(SCENERY_LAYERS - 1u));
}

/* A stage's things come in at the right edge when it begins: what is in the field then stays the stage before. */
static void test_a_place_belongs_to_the_stage_that_had_begun(void) {
    const int64_t begun[LORE_STAGES] = {SCENERY_ALWAYS, PX(3000), PX(9000), SCENERY_NOT_YET, SCENERY_NOT_YET};
    int64_t edge = 3000 / 3 + FIELD; /* the mid layer: a pixel for three */
    CHECK(scenery_stage_of(begun, SCENERY_MID, 0, FIELD) == 0 && scenery_stage_of(begun, SCENERY_MID, edge - 1, FIELD) == 0);
    CHECK(scenery_stage_of(begun, SCENERY_MID, edge, FIELD) == 1);
    CHECK(scenery_stage_of(begun, SCENERY_MID, 9000 / 3 + FIELD, FIELD) == 2);
    CHECK(scenery_stage_of(begun, SCENERY_MID, INT64_MAX - 1, FIELD) == 2); /* what has not begun never comes */
    CHECK(scenery_stage_of(begun, SCENERY_FAR, 3000 / 8 + FIELD, FIELD) == 1 && scenery_stage_of(begun, SCENERY_FAR, 3000 / 8 + FIELD - 1, FIELD) == 0); /* each layer at its own pace */
}

static void test_the_stages_before_and_past_the_flight(void) {
    const int64_t none[LORE_STAGES] = {SCENERY_ALWAYS, SCENERY_NOT_YET, SCENERY_NOT_YET, SCENERY_NOT_YET, SCENERY_NOT_YET};
    const int64_t all[LORE_STAGES] = {SCENERY_ALWAYS, SCENERY_ALWAYS, SCENERY_ALWAYS, SCENERY_ALWAYS, SCENERY_ALWAYS};
    const int64_t opening[LORE_STAGES] = {SCENERY_ALWAYS, SCENERY_ALWAYS, SCENERY_ALWAYS, SCENERY_NOT_YET, SCENERY_NOT_YET};
    CHECK(scenery_stage_of(none, SCENERY_FAR, 0, FIELD) == 0 && scenery_stage_of(none, SCENERY_FAR, 1 << 30, FIELD) == 0);
    CHECK(scenery_stage_of(none, SCENERY_FAR, -5000, FIELD) == 0); /* a place before the first: the first stage */
    CHECK(scenery_stage_of(all, SCENERY_FAR, 0, FIELD) == LORE_STAGES - 1u && scenery_stage_of(all, SCENERY_FAR, -5000, FIELD) == LORE_STAGES - 1u);
    CHECK(scenery_stage_of(opening, SCENERY_CLOUDS, 0, FIELD) == 2);
}

static void test_a_cell_always_holds_the_same_thing(void) {
    for (int64_t cell = -3; cell < 200; cell++) {
        struct scenery_item item = scenery_item_at(SCENERY_SEED, SCENERY_FAR, cell, LORE_HOME_MARSH);
        struct scenery_item again = scenery_item_at(SCENERY_SEED, SCENERY_FAR, cell, LORE_HOME_MARSH);
        CHECK(item.kind == again.kind && item.at == again.at && item.width == again.width && item.grain == again.grain);
        CHECK(item.kind == SCENERY_NOTHING || item.kind == SCENERY_HILL);
        CHECK(item.kind == SCENERY_NOTHING || (item.width >= 190 && item.width <= 300 && item.height >= 18 && item.height <= 44 && item.at >= 0));
    }
}

/* Open water is nearly empty, the storm is all cloud, and only the marsh and the shore have tufts. */
static void test_each_stage_has_its_own_scenery(void) {
    uint32_t islets = 0, clouds = 0, lighthouses = 0, tufts = 0;
    for (int64_t cell = 0; cell < 400; cell++) {
        islets += scenery_item_at(SCENERY_SEED, SCENERY_FAR, cell, LORE_OPEN_WATER).kind == SCENERY_ISLET ? 1u : 0u;
        clouds += scenery_item_at(SCENERY_SEED, SCENERY_CLOUDS, cell, LORE_STORM_FRONT).kind == SCENERY_CLOUD ? 1u : 0u;
        lighthouses += scenery_item_at(SCENERY_SEED, SCENERY_FAR, cell, LORE_MOON_ROAD).kind == SCENERY_LIGHTHOUSE ? 1u : 0u;
        tufts += scenery_item_at(SCENERY_SEED, SCENERY_FRONT, cell, LORE_STORM_FRONT).kind != SCENERY_NOTHING ? 1u : 0u;
    }
    CHECK(islets > 60u && islets < 140u); /* two cells in eight */
    CHECK(clouds > 260u && clouds < 340u); /* six cells in eight */
    CHECK(lighthouses > 100u && lighthouses < 200u);
    CHECK(tufts == 0);
}

static void test_a_cell_out_of_bounds_is_still_a_cell(void) {
    struct scenery_item far_off = scenery_item_at(SCENERY_SEED, SCENERY_MID, INT64_MAX, LORE_HOME_MARSH);
    struct scenery_item no_layer = scenery_item_at(SCENERY_SEED, 99, 4, 99), last = scenery_item_at(SCENERY_SEED, SCENERY_LAYERS - 1u, 4, LORE_STAGES - 1u);
    struct scenery_item before = scenery_item_at(SCENERY_SEED, SCENERY_MID, INT64_MIN, LORE_MOON_ROAD);
    CHECK(far_off.kind == SCENERY_NOTHING || (far_off.width >= 70 && far_off.at + far_off.width <= 170));
    CHECK(before.kind == SCENERY_NOTHING || before.kind == SCENERY_ROCK);
    CHECK(no_layer.kind == last.kind && no_layer.at == last.at && no_layer.width == last.width);
    CHECK(scenery_item_at(SCENERY_SEED, SCENERY_FRONT, 0, LORE_OPEN_WATER).kind == SCENERY_NOTHING);
}

static void test_the_wave_sways_and_comes_back(void) {
    int32_t highest = 0, lowest = 0;
    CHECK(scenery_wave(0) == 0 && scenery_wave(SCENERY_WAVE_TURN / 4u) == SCENERY_WAVE_WHOLE);
    CHECK(scenery_wave(SCENERY_WAVE_TURN / 2u) == 0 && scenery_wave(3u * SCENERY_WAVE_TURN / 4u) == -SCENERY_WAVE_WHOLE);
    for (uint32_t at = 0; at < 3u * SCENERY_WAVE_TURN; at++) {
        int32_t now = scenery_wave(at), next = scenery_wave(at + 1u);
        highest = now > highest ? now : highest, lowest = now < lowest ? now : lowest;
        CHECK(next - now <= 4 && now - next <= 4); /* no leap anywhere, the turn's end included */
    }
    CHECK(highest == SCENERY_WAVE_WHOLE && lowest == -SCENERY_WAVE_WHOLE);
    CHECK(scenery_wave(UINT32_MAX) >= -SCENERY_WAVE_WHOLE && scenery_wave(UINT32_MAX) <= SCENERY_WAVE_WHOLE);
}

static void test_the_stars_stand_in_their_sky(void) {
    int32_t x, y, x2, y2;
    uint8_t bright, bright2;
    for (uint32_t i = 0; i < 300u; i++) {
        scenery_star(SCENERY_SEED, i, 640, 230, &x, &y, &bright);
        scenery_star(SCENERY_SEED, i, 640, 230, &x2, &y2, &bright2);
        CHECK(x >= 0 && x < 640 && y >= 0 && y < 230 && bright >= 40);
        CHECK(x == x2 && y == y2 && bright == bright2);
    }
    scenery_star(SCENERY_SEED, 3, 0, -4, &x, &y, &bright); /* a sky of no size: a star at its corner */
    CHECK(x == 0 && y == 0);
}

int main(void) {
    test_the_same_three_give_the_same_number();
    test_the_seed_pins_the_sea();
    test_far_things_move_slower();
    test_a_flight_that_has_not_moved_has_no_parallax();
    test_a_place_belongs_to_the_stage_that_had_begun();
    test_the_stages_before_and_past_the_flight();
    test_a_cell_always_holds_the_same_thing();
    test_each_stage_has_its_own_scenery();
    test_a_cell_out_of_bounds_is_still_a_cell();
    test_the_wave_sways_and_comes_back();
    test_the_stars_stand_in_their_sky();
    return failures;
}
