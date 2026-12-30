/* gamekit: a board's cells and the point in them, presses, the pictures'
 * bounds, the random source, the choice among equals, and the search on a
 * game small enough to know the answers of (taking sticks from a heap). */
#include "gamekit.h"

#include <string.h>

#include "check.h"

static void test_a_board_fits_its_room(void) {
    struct canvas_rect room = {10, 20, 100, 60};
    struct gamekit_grid g = gamekit_grid_fit(room, 4, 2, 40);
    struct canvas_rect cell = gamekit_grid_cell(&g, 3, 1);
    CHECK(g.cell == 25 && g.x == 10 && g.y == 25);
    CHECK(cell.x == 85 && cell.y == 50 && cell.w == 25 && cell.h == 25);
    g = gamekit_grid_fit(room, 4, 2, 10); /* the cells no larger than asked: centred */
    CHECK(g.cell == 10 && g.x == 40 && g.y == 40);
}

static void test_cells_outside_the_board_are_none(void) {
    struct gamekit_grid g = gamekit_grid_fit((struct canvas_rect){10, 20, 100, 60}, 4, 2, 40);
    CHECK(gamekit_grid_cell(&g, 4, 0).w == 0 && gamekit_grid_cell(&g, 0, 2).w == 0);
    CHECK(gamekit_grid_cell(&g, -1, 0).w == 0 && gamekit_grid_cell(&g, 0, -1).h == 0);
}

static void test_a_point_finds_its_cell(void) {
    struct gamekit_grid g = gamekit_grid_fit((struct canvas_rect){10, 20, 100, 60}, 4, 2, 40);
    int32_t col = -1, row = -1;
    CHECK(gamekit_grid_at(&g, 10, 25, &col, &row) && col == 0 && row == 0);
    CHECK(gamekit_grid_at(&g, 109, 74, &col, &row) && col == 3 && row == 1);
    CHECK(gamekit_grid_at(&g, 35, 49, &col, &row) && col == 1 && row == 0);
    CHECK(!gamekit_grid_at(&g, 110, 30, &col, &row)); /* past the right edge */
    CHECK(!gamekit_grid_at(&g, 9, 30, &col, &row));
    CHECK(!gamekit_grid_at(&g, 30, 24, &col, &row));
    CHECK(!gamekit_grid_at(&g, 30, 75, &col, &row));
}

static void test_a_board_that_cannot_be(void) {
    struct canvas_rect room = {10, 20, 100, 60};
    struct gamekit_grid none = gamekit_grid_fit(room, 0, 2, 40), cramped = gamekit_grid_fit(room, 200, 2, 40);
    struct gamekit_grid no_room = gamekit_grid_fit((struct canvas_rect){0, 0, 0, 0}, 4, 4, 40);
    int32_t col = 0, row = 0;
    CHECK(none.cell == 0 && !gamekit_grid_at(&none, 20, 30, &col, &row));
    CHECK(cramped.cell == 0 && !gamekit_grid_at(&cramped, 20, 30, &col, &row));
    CHECK(no_room.cell == 0 && gamekit_grid_cell(&no_room, 0, 0).w == 0);
    CHECK(gamekit_grid_fit(room, 4, -1, 40).cell == 0 && gamekit_grid_fit(room, 4, 2, -5).cell == 0);
}

static void test_a_press_is_a_button_going_down(void) {
    CHECK(gamekit_pressed(1u, 0u, 1u));
    CHECK(!gamekit_pressed(1u, 1u, 1u)); /* held */
    CHECK(!gamekit_pressed(0u, 1u, 1u)); /* let go */
    CHECK(gamekit_pressed(5u, 1u, 4u) && !gamekit_pressed(5u, 1u, 1u));
    CHECK(!gamekit_pressed(0u, 0u, 4u));
}

#define SIDE 40

static void test_pictures_stay_in_their_cell(void) {
    static uint32_t px[SIDE * 3 * SIDE * 3];
    struct canvas c = {.px = px, .width = SIDE * 3, .height = SIDE * 3, .stride = SIDE * 3};
    struct canvas_rect cell = {SIDE, SIDE, SIDE, SIDE};
    memset(px, 0, sizeof px);
    gamekit_tile(&c, cell, canvas_rgba(255, 255, 255, 255));
    gamekit_disc(&c, cell, 4, canvas_rgba(200, 10, 10, 255), canvas_rgba(90, 0, 0, 255));
    gamekit_dot(&c, cell, 8, canvas_rgba(0, 255, 0, 255));
    CHECK(canvas_get(&c, SIDE + SIDE / 2, SIDE + SIDE / 2) == canvas_rgba(0, 255, 0, 255)); /* the dot, on top, in the middle */
    CHECK(canvas_get(&c, SIDE + 8, SIDE + SIDE / 2) != 0);
    for (int32_t i = 0; i < SIDE * 3; i++) {
        CHECK(canvas_get(&c, i, SIDE - 1) == 0 && canvas_get(&c, i, 2 * SIDE) == 0);
        CHECK(canvas_get(&c, SIDE - 1, i) == 0 && canvas_get(&c, 2 * SIDE, i) == 0);
    }
}

static void test_pictures_of_no_size_draw_nothing(void) {
    static uint32_t px[SIDE * SIDE];
    struct canvas c = {.px = px, .width = SIDE, .height = SIDE, .stride = SIDE};
    struct canvas_rect nothing = {5, 5, 0, 0}, outside = {SIDE * 4, SIDE * 4, SIDE, SIDE};
    memset(px, 0, sizeof px);
    gamekit_tile(&c, nothing, 0xffffffffu);
    gamekit_disc(&c, nothing, 3, 0xffffffffu, 0xffffffffu);
    gamekit_disc(&c, outside, 3, 0xffffffffu, 0xffffffffu);
    gamekit_dot(&c, outside, 6, 0xffffffffu);
    for (int32_t i = 0; i < SIDE * SIDE; i++) {
        CHECK(px[i] == 0);
    }
}

static void test_the_strip_without_a_font_is_its_plate(void) {
    static uint32_t px[SIDE * SIDE];
    struct canvas c = {.px = px, .width = SIDE, .height = SIDE, .stride = SIDE};
    memset(px, 0, sizeof px);
    gamekit_status(&c, NULL, (struct canvas_rect){0, 10, SIDE, 20}, "left", "right");
    CHECK(canvas_get(&c, SIDE / 2, 20) != 0 && canvas_get(&c, SIDE / 2, 5) == 0 && canvas_get(&c, SIDE / 2, 31) == 0);
}

static void test_a_seed_gives_its_numbers_again(void) {
    struct gamekit_random a, b, other;
    bool differs = false;
    gamekit_random_seed(&a, 42), gamekit_random_seed(&b, 42), gamekit_random_seed(&other, 43);
    for (int i = 0; i < 100; i++) {
        uint32_t from_a = gamekit_random_below(&a, 1000u);
        CHECK(from_a == gamekit_random_below(&b, 1000u));
        differs = differs || from_a != gamekit_random_below(&other, 1000u);
    }
    CHECK(differs);
}

static void test_numbers_stay_below(void) {
    struct gamekit_random r;
    uint32_t seen[6] = {0};
    gamekit_random_seed(&r, 7);
    for (int i = 0; i < 6000; i++) {
        uint32_t n = gamekit_random_below(&r, 6u);
        CHECK(n < 6u);
        seen[n < 6u ? n : 0]++;
    }
    for (int i = 0; i < 6; i++) {
        CHECK(seen[i] > 800u && seen[i] < 1200u); /* each about a sixth */
    }
    CHECK(gamekit_random_below(&r, 0u) == 0u && gamekit_random_below(&r, 1u) == 0u);
}

static void test_the_system_seeds_differently(void) {
    struct gamekit_random a, b;
    gamekit_random_from_system(&a);
    gamekit_random_from_system(&b);
    CHECK(a.state != b.state);
}

static void test_the_best_score_is_picked(void) {
    static const int32_t one_best[] = {3, -2, 9, 4}, equals[] = {5, 1, 5, 5}, negative[] = {-7, -3, -9};
    struct gamekit_random r;
    uint32_t picked[4] = {0};
    gamekit_random_seed(&r, 1);
    CHECK(gamekit_pick_best(one_best, 4, &r) == 2u && gamekit_pick_best(negative, 3, &r) == 1u);
    CHECK(gamekit_pick_best(one_best, 0, &r) == 0u && gamekit_pick_best(one_best, 1, &r) == 0u);
    for (int i = 0; i < 3000; i++) {
        picked[gamekit_pick_best(equals, 4, &r) % 4u]++;
    }
    CHECK(picked[1] == 0u); /* never the lesser one */
    CHECK(picked[0] > 800u && picked[2] > 800u && picked[3] > 800u); /* each of the equals about a third */
}

/* ── the search, on a heap of sticks: a move takes one, two or three, and
 * the side that takes the last one wins. The side to move wins exactly when
 * the heap is not a multiple of four, by leaving one. ───────────────────── */

struct heap {
    uint8_t sticks, turn;
};

static uint32_t heap_successors(const void *position, struct gamekit_position *out) {
    struct heap h;
    uint32_t n = 0;
    memcpy(&h, position, sizeof h);
    for (uint8_t take = 1; take <= 3 && take <= h.sticks; take++) {
        struct heap next = {(uint8_t)(h.sticks - take), (uint8_t)(3 - h.turn)};
        memcpy(out[n++].bytes, &next, sizeof next);
    }
    return n;
}

static int32_t heap_to_move(const void *position) {
    struct heap h;
    memcpy(&h, position, sizeof h);
    return h.turn;
}

/* An empty heap: the side to move had the last stick taken from under it. */
static int32_t heap_worth(const void *position, int32_t side, bool ended) {
    struct heap h;
    memcpy(&h, position, sizeof h);
    return !ended ? 0 : (h.turn == side ? -1000 : 1000);
}

static const struct gamekit_rules heap_rules = {heap_successors, heap_to_move, heap_worth};

static uint32_t best_take(uint8_t sticks, uint8_t turn, uint32_t node_limit, struct gamekit_search *s) {
    struct gamekit_position root;
    struct heap h = {sticks, turn};
    *s = (struct gamekit_search){.rules = &heap_rules, .node_limit = node_limit};
    memcpy(root.bytes, &h, sizeof h);
    return gamekit_search_best(s, root.bytes, 16) + 1u;
}

static void test_the_search_finds_the_winning_move(void) {
    struct gamekit_search s;
    for (uint8_t sticks = 1; sticks <= 15; sticks++) {
        uint32_t take = best_take(sticks, 1, 1000000u, &s), take_as_second = best_take(sticks, 2, 1000000u, &s);
        if (sticks % 4 != 0) {
            CHECK(take == sticks % 4u && take_as_second == sticks % 4u); /* leaves a multiple of four */
        }
        CHECK(take >= 1u && take <= 3u && take <= sticks);
        CHECK(!s.cut_short && s.depth == 16);
    }
}

static void test_the_search_stops_at_its_limit(void) {
    static const uint32_t limits[] = {0, 1, 2, 3, 5, 17, 100, 1000};
    struct gamekit_search s;
    for (uint32_t i = 0; i < sizeof limits / sizeof limits[0]; i++) {
        uint32_t take = best_take(15, 1, limits[i], &s);
        CHECK(s.nodes <= limits[i]);
        CHECK(take >= 1u && take <= 3u); /* a legal move whatever was left unseen */
        CHECK(s.cut_short && s.depth < 16);
    }
    CHECK(best_take(15, 1, 0, &s) == 1u && s.depth == 0); /* nothing seen: the first move */
}

static void test_the_search_of_a_finished_game(void) {
    struct gamekit_search s;
    CHECK(best_take(0, 1, 1000u, &s) == 1u); /* no successor: place 0 */
    CHECK(!s.cut_short);
}

int main(void) {
    RUN(test_a_board_fits_its_room);
    RUN(test_cells_outside_the_board_are_none);
    RUN(test_a_point_finds_its_cell);
    RUN(test_a_board_that_cannot_be);
    RUN(test_a_press_is_a_button_going_down);
    RUN(test_pictures_stay_in_their_cell);
    RUN(test_pictures_of_no_size_draw_nothing);
    RUN(test_the_strip_without_a_font_is_its_plate);
    RUN(test_a_seed_gives_its_numbers_again);
    RUN(test_numbers_stay_below);
    RUN(test_the_system_seeds_differently);
    RUN(test_the_best_score_is_picked);
    RUN(test_the_search_finds_the_winning_move);
    RUN(test_the_search_stops_at_its_limit);
    RUN(test_the_search_of_a_finished_game);
    return check_failures == 0 ? 0 : 1;
}
