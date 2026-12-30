/* painting: the brush's peaks, and the pictures themselves into a canvas in memory: every stage, every scene of the opening, the cards; all inside their canvas and their budget of drawing operations. */
#include "painting.h"

#include <stdlib.h>
#include <string.h>

#include "brush.h"
#include "cards.h"
#include "check.h"
#include "frames.h"
#include "lore.h"
#include "opening.h"

#define GUARD 8
#define GUARD_COLOUR 0x12345678u
#define BUDGET 1500u /* drawing operations a frame of the fullest field may take, cards and all: most are thin rectangles */

static struct canvas field;
static uint32_t *pixels;
static struct canvas_font font;
static struct riskybirds run;
static struct scene scene;

static uint64_t operations_of_a_frame(void) {
    uint64_t before = brush_operations();
    painting_field(&field, &run, &scene);
    return brush_operations() - before;
}

/* How many of the field's pixels differ between the picture as it is and `other`. */
static uint32_t differing(const uint32_t *other) {
    uint32_t count = 0;
    for (int32_t i = 0; i < PAINTING_W * PAINTING_H; i++) {
        count += field.px[i] != other[i] ? 1u : 0u;
    }
    return count;
}

/* ── the brush ─────────────────────────────────────────────────────────── */

/* A slope's thin triangles cover the width times a band's rows: a wide peak is cut into thin bands, a narrow one into thick. */
static void test_a_peak_is_cut_into_bands_by_its_width(void) {
    CHECK(brush_band_rows(100) == 10 && brush_bands(170, 100) == 17);
    CHECK(brush_band_rows(300) == BRUSH_BAND_LEAST && brush_bands(44, 300) == 11);
    CHECK(brush_band_rows(6) == BRUSH_BAND_MOST && brush_bands(9, 6) == 1);
    CHECK(brush_band_rows(100000) == BRUSH_BAND_LEAST && brush_bands(40, 100000) == 10);
    for (int32_t width = 1; width < 2000; width++) {
        CHECK(width * brush_band_rows(width) <= BRUSH_SLIVERS || brush_band_rows(width) == BRUSH_BAND_LEAST);
    }
}

static void test_a_peak_of_no_size_has_no_band(void) {
    CHECK(brush_bands(0, 100) == 0 && brush_bands(-30, 100) == 0);
    CHECK(brush_band_rows(0) == BRUSH_BAND_MOST && brush_band_rows(-7) == BRUSH_BAND_MOST && brush_bands(10, 0) == 1);
}

static void test_a_slope_runs_from_the_apex_to_the_foot(void) {
    CHECK(brush_slope_at(100, 40, 0, 60) == 100 && brush_slope_at(100, 40, 30, 60) == 70 && brush_slope_at(100, 40, 60, 60) == 40);
    CHECK(brush_slope_at(100, 160, 15, 60) == 115);
    CHECK(brush_slope_at(100, 40, -5, 60) == 100 && brush_slope_at(100, 40, 999, 60) == 40); /* above the top, below the base */
    CHECK(brush_slope_at(100, 40, 3, 0) == 40 && brush_slope_at(100, 40, 3, -8) == 40);      /* a peak of no height: its foot */
}

static void test_a_peak_fills_its_triangle_and_nothing_else(void) {
    const struct brush_peak peak = {100, 220, 200, 150, 80};
    const canvas_color left = canvas_rgba(200, 0, 0, 255), right = canvas_rgba(0, 0, 200, 255);
    uint64_t before = brush_operations();
    canvas_fill(&field, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H}, 0);
    brush_peak(&field, &peak, left, right);
    CHECK(brush_operations() - before == 4u * (uint64_t)brush_bands(120, 120));
    CHECK(canvas_get(&field, 140, 190) == left && canvas_get(&field, 170, 190) == right && canvas_get(&field, 150, 90) == right);
    CHECK(canvas_get(&field, 104, 100) == 0 && canvas_get(&field, 215, 100) == 0); /* beside the slopes */
    CHECK(canvas_get(&field, 150, 78) == 0 && canvas_get(&field, 150, 200) == 0);  /* above the top, below the base */
    CHECK(canvas_get(&field, 105, 196) == left && canvas_get(&field, 212, 196) == right); /* inside, near the feet */
}

static void test_a_peak_of_no_size_draws_nothing(void) {
    const struct brush_peak flat = {100, 220, 200, 150, 200}, thin = {100, 100, 200, 100, 80}, upside = {100, 220, 80, 150, 200};
    uint64_t before = brush_operations();
    canvas_fill(&field, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H}, 0);
    brush_peak(&field, &flat, 0xffffffffu, 0xffffffffu);
    brush_peak(&field, &thin, 0xffffffffu, 0xffffffffu);
    brush_peak(&field, &upside, 0xffffffffu, 0xffffffffu);
    CHECK(brush_operations() == before && canvas_get(&field, 150, 150) == 0);
}

static void test_a_part_of_a_peak_is_its_rows_only(void) {
    const struct brush_peak peak = {100, 220, 200, 150, 80};
    const canvas_color colour = canvas_rgba(0, 200, 0, 255);
    canvas_fill(&field, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H}, 0);
    brush_peak_part(&field, &peak, 60, 90, colour, colour);
    CHECK(canvas_get(&field, 150, 139) == 0 && canvas_get(&field, 150, 140) == colour && canvas_get(&field, 150, 169) == colour);
    CHECK(canvas_get(&field, 150, 170) == 0);
    brush_peak_part(&field, &peak, -40, 4000, colour, colour); /* rows out of bounds: the whole peak, no more */
    CHECK(canvas_get(&field, 150, 82) == colour && canvas_get(&field, 150, 199) == colour && canvas_get(&field, 150, 200) == 0);
}

/* ── the pictures ──────────────────────────────────────────────────────── */

static void test_every_stage_is_drawn_inside_its_canvas(void) {
    static uint32_t first[PAINTING_W * PAINTING_H];
    for (uint32_t stage = 0; stage < LORE_STAGES; stage++) {
        frames_busy(stage, 600, &run, &scene);
        canvas_fill(&field, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H}, 0);
        CHECK(operations_of_a_frame() > 100u);
        CHECK(differing(first) > 100000u); /* a stage is not the one before: most of the field is other colours */
        CHECK(canvas_get(&field, 5, 5) >> 24 == 255u && canvas_get(&field, 600, 290) >> 24 == 255u); /* no glass shows through */
        memcpy(first, field.px, sizeof first);
    }
    CHECK(frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

static void test_the_same_moment_is_the_same_picture(void) {
    static uint32_t first[PAINTING_W * PAINTING_H];
    frames_busy(LORE_MOON_ROAD, 600, &run, &scene);
    (void)operations_of_a_frame();
    memcpy(first, field.px, sizeof first);
    frames_busy(LORE_HOME_MARSH, 600, &run, &scene);
    (void)operations_of_a_frame();
    frames_busy(LORE_MOON_ROAD, 600, &run, &scene);
    (void)operations_of_a_frame();
    CHECK(differing(first) == 0);
    scene.clock += 15u;
    (void)operations_of_a_frame();
    CHECK(differing(first) > 20u); /* and a moment later it has moved */
}

static void test_the_fullest_field_keeps_its_budget(void) {
    uint64_t most = 0;
    for (uint32_t stage = 0; stage < LORE_STAGES; stage++) {
        const struct cards_end end = {.run = &run, .scene = &scene, .best = 5};
        uint64_t before;
        frames_fullest(stage, &run, &scene);
        painting_field(&field, &run, &scene); /* the stage's backdrop is made here, once, and is not a frame's work */
        before = brush_operations();
        painting_field(&field, &run, &scene);
        cards_stage_line(&field, &font, run.ticks);
        cards_flight_end(&field, &font, &end);
        most = brush_operations() - before > most ? brush_operations() - before : most;
    }
    fprintf(stderr, "painting_test: the fullest field took %llu drawing operations\n", (unsigned long long)most);
    CHECK(most > 300u && most <= BUDGET);
    CHECK(frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

/* A stage turning makes its backdrop anew only when the palette's number changes, not every frame. */
static void test_the_backdrop_is_made_once_for_a_palette(void) {
    uint64_t made, kept;
    uint32_t turn_a, turn_b;
    frames_busy(LORE_OPEN_WATER, 40, &run, &scene);
    made = operations_of_a_frame();
    kept = operations_of_a_frame();
    CHECK(made > kept + 300u); /* the sky's rows and the water's were made, once */
    run.ticks++;
    (void)painting_palette(run.ticks - 1u, &turn_a), (void)painting_palette(run.ticks, &turn_b);
    CHECK(turn_a == turn_b && operations_of_a_frame() < made - 300u);
    (void)painting_palette(lore_stage_start(LORE_OPEN_WATER) + 290u, &turn_a);
    (void)painting_palette(lore_stage_start(LORE_OPEN_WATER) + LORE_TURN + 5000u, &turn_b);
    CHECK(turn_a != turn_b);
}

static void test_the_dip_lowers_the_picture_inside_the_field(void) {
    static uint32_t level[PAINTING_W * PAINTING_H];
    frames_busy(LORE_STORM_FRONT, 600, &run, &scene);
    (void)operations_of_a_frame();
    memcpy(level, field.px, sizeof level);
    scene.dip = SCENE_DIP_STEPS;
    (void)operations_of_a_frame();
    CHECK(differing(level) > 1000u);
    CHECK(field.px[(PAINTING_WATER + 3) * PAINTING_W + 7] == level[PAINTING_WATER * PAINTING_W + 7]); /* three rows lower */
    CHECK(frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

static void test_a_canvas_too_small_takes_what_fits(void) {
    struct canvas small = field;
    small.width = 100, small.height = 2; /* lower than the dip: the dip is left out */
    frames_fullest(LORE_MORNING_SHORE, &run, &scene);
    painting_field(&small, &run, &scene);
    CHECK(frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

static void test_the_opening_and_the_cards_are_drawn(void) {
    const struct cards_end end = {.run = &run, .scene = &scene, .best = 5};
    uint64_t before;
    for (uint32_t clock = 0; clock < LORE_SCENES * LORE_SCENE_STEPS + 40u; clock += 13u) {
        opening_paint(&field, &font, clock);
        before = brush_operations();
        opening_paint(&field, &font, clock);
        CHECK(brush_operations() - before > 50u && brush_operations() - before <= BUDGET);
    }
    CHECK(opening_is_over(LORE_SCENES * LORE_SCENE_STEPS) && !opening_is_over(LORE_SCENES * LORE_SCENE_STEPS - 1u) && !opening_is_over(0));
    frames_ended(LORE_OPEN_WATER, CARDS_END_AFTER - 1u, &run, &scene);
    before = brush_operations();
    cards_flight_end(&field, &font, &end);
    CHECK(brush_operations() == before); /* not yet: the fall is seen first */
    scene.settled = CARDS_END_AFTER;
    cards_flight_end(&field, &font, &end);
    cards_title(&field, &font);
    cards_plate(&field, &font, "Paused.");
    CHECK(brush_operations() > before + 6u && frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

static void test_the_opening_is_the_same_at_the_same_step(void) {
    static struct riskybirds a, b;
    static struct scene scene_a, scene_b;
    opening_stage(300, &a, &scene_a), opening_stage(300, &b, &scene_b);
    CHECK(memcmp(&a, &b, sizeof a) == 0 && memcmp(&scene_a, &scene_b, sizeof scene_a) == 0);
    CHECK(lore_stage_at(a.ticks) == lore_scene_stage(1) && a.followers == 5u && !a.over);
    opening_stage(UINT32_MAX, &a, &scene_a); /* past its end: the last scene's last moment */
    opening_stage(LORE_SCENES * LORE_SCENE_STEPS - 1u, &b, &scene_b);
    CHECK(memcmp(&a, &b, sizeof a) == 0 && lore_stage_at(a.ticks) == LORE_MORNING_SHORE);
}

/* A flight flown by a simple hand, followed and painted step by step until the leader is lost and the picture has settled. */
static void test_a_flight_is_painted_from_its_first_step_to_its_end(void) {
    const struct cards_end end = {.run = &run, .scene = &scene, .best = 0};
    uint32_t steps = 0;
    riskybirds_new(&run, 2026);
    scene_new(&scene, 2026);
    for (; steps < 20000u && !run.over; steps++) {
        struct riskybirds before = run;
        riskybirds_step(&run, run.y > RISKYBIRDS_PX(180) ? -1 : 0);
        scene_follow(&scene, &before, &run);
        CHECK(operations_of_a_frame() <= BUDGET);
        cards_stage_line(&field, &font, run.ticks);
    }
    CHECK(run.over && steps > 60u);
    while (scene_is_settling(&scene, &run)) {
        scene_drift(&scene, &run);
        CHECK(operations_of_a_frame() <= BUDGET);
        cards_flight_end(&field, &font, &end);
    }
    CHECK(scene.shown_score == run.score && frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

static void test_a_new_best_is_a_score_above_the_best(void) {
    CHECK(cards_is_a_new_best(11, 10) && !cards_is_a_new_best(10, 10) && !cards_is_a_new_best(0, 0) && cards_is_a_new_best(1, 0));
}

int main(void) {
    pixels = frames_canvas(&field, GUARD, GUARD_COLOUR);
    if (pixels == NULL || !frames_font(&font)) {
        fprintf(stderr, "painting_test: no memory, or no font\n");
        return 1;
    }
    test_a_peak_is_cut_into_bands_by_its_width();
    test_a_peak_of_no_size_has_no_band();
    test_a_slope_runs_from_the_apex_to_the_foot();
    test_a_peak_fills_its_triangle_and_nothing_else();
    test_a_peak_of_no_size_draws_nothing();
    test_a_part_of_a_peak_is_its_rows_only();
    test_every_stage_is_drawn_inside_its_canvas();
    test_the_same_moment_is_the_same_picture();
    test_the_fullest_field_keeps_its_budget();
    test_the_backdrop_is_made_once_for_a_palette();
    test_the_dip_lowers_the_picture_inside_the_field();
    test_a_canvas_too_small_takes_what_fits();
    test_the_opening_and_the_cards_are_drawn();
    test_the_opening_is_the_same_at_the_same_step();
    test_a_flight_is_painted_from_its_first_step_to_its_end();
    test_a_new_best_is_a_score_above_the_best();
    free(pixels);
    return failures;
}
