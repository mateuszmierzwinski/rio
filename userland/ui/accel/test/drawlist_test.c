#include "drawlist.h"

#include <stdio.h>

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static struct accel_quad quads[8];
static struct accel_batch batches[4];

static struct accel_list fresh(void) {
    struct accel_list l;
    accel_list_init(&l, quads, 8, batches, 4, 1280, 720);
    return l;
}

/* Items that share a texture and a clip are one draw; a change of either starts another. */
static void test_quads_join_a_batch_until_something_changes(void) {
    struct accel_list l = fresh();
    accel_fill(&l, (struct accel_rect){0, 0, 10, 10}, 0xff000000u);
    accel_round(&l, (struct accel_rect){5, 5, 10, 10}, 3, 0xffffffffu);
    CHECK(l.n == 2 && l.nb == 1 && batches[0].count == 2 && batches[0].texture == ACCEL_NO_TEXTURE);
    accel_picture(&l, (struct accel_rect){0, 0, 64, 64}, 7, (struct accel_rect){0, 0, 1, 1}, 0, 0xffffffffu);
    CHECK(l.nb == 2 && batches[1].first == 2 && batches[1].count == 1 && batches[1].texture == 7);
    accel_clip(&l, 100, 100, 50, 50);
    accel_picture(&l, (struct accel_rect){0, 0, 64, 64}, 7, (struct accel_rect){0, 0, 1, 1}, 0, 0xffffffffu);
    CHECK(l.nb == 3 && batches[2].clip_x == 100 && batches[2].clip_w == 50);
    accel_list_reset(&l);
    CHECK(l.n == 0 && l.nb == 0 && l.clip_w == 1280 && l.clip_h == 720);
}

static void test_a_quad_carries_what_the_shader_reads(void) {
    struct accel_list l = fresh();
    accel_gradient(&l, (struct accel_rect){10, 20, 30, 40}, 0xffff0000u, 0x80000080u);
    CHECK(quads[0].rect[0] == 10 && quads[0].rect[1] == 20 && quads[0].rect[2] == 30 && quads[0].rect[3] == 40);
    CHECK(quads[0].color[0] == 1.0f && quads[0].color[1] == 0.0f && quads[0].color[3] == 1.0f);
    CHECK(quads[0].color2[2] > 0.50f && quads[0].color2[2] < 0.51f && quads[0].color2[3] > 0.50f);
    CHECK(quads[0].shape[2] == (float)ACCEL_SOLID && quads[0].shape[0] == 0.0f);
    accel_shadow(&l, (struct accel_rect){0, 0, 100, 100}, 8, 24, 0x60000000u);
    CHECK(quads[1].shape[0] == 8 && quads[1].shape[1] == 24 && quads[1].shape[3] == 24); /* soft, and reaching past */
    accel_glyph(&l, (struct accel_rect){0, 0, 8, 12}, 3, (struct accel_rect){0.25f, 0.5f, 0.125f, 0.25f}, 0xff102030u);
    CHECK(quads[2].shape[2] == (float)ACCEL_GLYPH && quads[2].uv[0] == 0.25f && quads[2].uv[2] == 0.375f &&
          quads[2].uv[3] == 0.75f);
    accel_picture(&l, (struct accel_rect){0, 0, 8, 8}, 3, (struct accel_rect){0, 0, 1, 1}, 6, 0xffffffffu);
    CHECK(quads[3].shape[2] == (float)ACCEL_PICTURE && quads[3].shape[0] == 6 && quads[3].shape[1] == 1);
}

/* A clip is cut to the target, and nothing is listed that could not show. */
static void test_clips_and_empty_things(void) {
    struct accel_list l = fresh();
    accel_clip(&l, -20, 700, 100, 100);
    CHECK(l.clip_x == 0 && l.clip_y == 700 && l.clip_w == 80 && l.clip_h == 20);
    accel_clip(&l, 2000, 0, 10, 10); /* wholly outside */
    CHECK(l.clip_w == 0);
    accel_fill(&l, (struct accel_rect){0, 0, 10, 10}, 0xff000000u);
    CHECK(l.n == 0 && l.dropped == 0);
    accel_clip_none(&l);
    accel_fill(&l, (struct accel_rect){0, 0, 0, 10}, 0xff000000u); /* no width */
    CHECK(l.n == 0);
}

/* A full list refuses and counts, and never writes past its storage. */
static void test_a_full_list_counts_what_it_drops(void) {
    struct accel_list l = fresh();
    for (uint32_t i = 0; i < 10; i++) {
        accel_fill(&l, (struct accel_rect){0, 0, 1, 1}, 0xff000000u);
    }
    CHECK(l.n == 8 && l.dropped == 2 && batches[0].count == 8);
    accel_list_reset(&l);
    for (uint32_t i = 0; i < 6; i++) { /* a new texture each time: batches run out first */
        accel_picture(&l, (struct accel_rect){0, 0, 1, 1}, 10 + i, (struct accel_rect){0, 0, 1, 1}, 0, 0xffffffffu);
    }
    CHECK(l.nb == 4 && l.n == 4 && l.dropped == 2);
}

/* Solid: a plain opaque fill or gradient. Anything soft, round, see-through or textured is not. */
static void test_which_quads_are_solid_and_how_runs_end(void) {
    struct accel_list l = fresh();
    accel_fill(&l, (struct accel_rect){0, 0, 10, 10}, 0xff102030u);
    accel_gradient(&l, (struct accel_rect){0, 0, 10, 10}, 0xff102030u, 0xff405060u);
    accel_fill(&l, (struct accel_rect){0, 0, 10, 10}, 0x80102030u);
    accel_round(&l, (struct accel_rect){0, 0, 10, 10}, 3, 0xffffffffu);
    accel_gradient(&l, (struct accel_rect){0, 0, 10, 10}, 0xff102030u, 0x00405060u);
    accel_fill(&l, (struct accel_rect){0, 0, 10, 10}, 0xff000000u);
    CHECK(accel_quad_solid(&quads[0]) && accel_quad_solid(&quads[1]) && !accel_quad_solid(&quads[2]));
    CHECK(!accel_quad_solid(&quads[3]) && !accel_quad_solid(&quads[4]) && accel_quad_solid(&quads[5]));
    CHECK(l.nb == 1 && accel_run_end(&l, &batches[0], 0) == 2 && accel_run_end(&l, &batches[0], 2) == 5);
    CHECK(accel_run_end(&l, &batches[0], 5) == 6);
    accel_picture(&l, (struct accel_rect){0, 0, 64, 64}, 7, (struct accel_rect){0, 0, 1, 1}, 0, 0xffffffffu);
    CHECK(!accel_quad_solid(&quads[6]) && accel_run_end(&l, &batches[1], 6) == 7);
}

/* An opaque picture with round corners: the round whole, then a column and two strips that are solid. */
static void test_an_opaque_picture_is_solid_but_for_its_corners(void) {
    struct accel_list l = fresh();
    accel_picture_opaque(&l, (struct accel_rect){100, 50, 200, 100}, 7, (struct accel_rect){0, 0, 1, 1}, 10);
    CHECK(l.n == 4 && l.nb == 1 && !accel_quad_solid(&quads[0]) && accel_quad_solid(&quads[1]));
    CHECK(quads[1].rect[0] == 110 && quads[1].rect[1] == 50 && quads[1].rect[2] == 180 && quads[1].rect[3] == 100);
    CHECK(quads[1].uv[0] > 0.049f && quads[1].uv[0] < 0.051f && quads[1].uv[2] > 0.949f && quads[1].uv[2] < 0.951f);
    CHECK(quads[2].rect[0] == 100 && quads[2].rect[1] == 60 && quads[2].rect[2] == 10 && quads[2].rect[3] == 80);
    CHECK(quads[3].rect[0] == 290 && quads[3].uv[1] > 0.099f && quads[3].uv[3] < 0.901f);
    CHECK(accel_run_end(&l, &batches[0], 0) == 1 && accel_run_end(&l, &batches[0], 1) == 4);
    accel_list_reset(&l);
    accel_picture_opaque(&l, (struct accel_rect){0, 0, 64, 64}, 7, (struct accel_rect){0, 0, 1, 1}, 0);
    CHECK(l.n == 1 && accel_quad_solid(&quads[0]) && quads[0].uv[2] == 1.0f);
    accel_picture_opaque(&l, (struct accel_rect){0, 0, 16, 16}, 7, (struct accel_rect){0, 0, 1, 1}, 10);
    CHECK(l.n == 2 && !accel_quad_solid(&quads[1])); /* too small for a middle: the round whole alone */
}

/* A layer is blended (never solid), carries its alpha, and joins a batch by its texture. */
static void test_a_layer_is_a_blended_quad_of_its_texture(void) {
    struct accel_list l = fresh();
    accel_layer(&l, (struct accel_rect){10, 20, 30, 40}, 5, (struct accel_rect){0, 0, 1, 1}, 255);
    accel_layer(&l, (struct accel_rect){10, 20, 30, 40}, 5, (struct accel_rect){0, 0, 1, 1}, 128);
    CHECK(l.n == 2 && l.nb == 1 && batches[0].texture == 5 && !accel_quad_solid(&quads[0]));
    CHECK(quads[0].shape[2] == (float)ACCEL_LAYER && quads[0].color[3] == 1.0f);
    CHECK(quads[1].color[3] > 0.50f && quads[1].color[3] < 0.51f && quads[1].rect[2] == 30);
    accel_picture(&l, (struct accel_rect){0, 0, 8, 8}, 5, (struct accel_rect){0, 0, 1, 1}, 0, 0xffffffffu);
    CHECK(accel_quad_paints(&quads[0]) == ACCEL_PAINTS_LAYER && accel_quad_paints(&quads[2]) == ACCEL_PAINTS_SHAPES);
    CHECK(l.nb == 1 && accel_run_end(&l, &batches[0], 0) == 2 && accel_run_end(&l, &batches[0], 2) == 3);
}

/* Glass: the patch stretched over the window, drawn in parts; a solid part needs no mask and hides what is under it. */
static void test_glass_is_cut_by_a_second_picture_unless_solid(void) {
    struct accel_list l = fresh();
    struct accel_rect window = {100, 100, 200, 100};
    accel_glass(&l, window, (struct accel_rect){100, 100, 200, 20}, 8, 9, 0x40ffffffu, false);
    accel_glass(&l, window, (struct accel_rect){100, 120, 200, 60}, 8, 9, 0x40ffffffu, true);
    accel_glass(&l, window, (struct accel_rect){100, 180, 200, 20}, 8, 9, 0x40ffffffu, false);
    CHECK(l.n == 3 && l.nb == 3 && batches[0].mask == 9 && batches[1].mask == 0 && batches[2].texture == 8);
    CHECK(accel_quad_paints(&quads[0]) == ACCEL_PAINTS_GLASS && accel_quad_paints(&quads[1]) == ACCEL_PAINTS_SOLID_GLASS);
    CHECK(!accel_quad_solid(&quads[0]) && accel_quad_solid(&quads[1]));
    CHECK(quads[1].uv[1] > 0.19f && quads[1].uv[1] < 0.21f && quads[1].uv[3] > 0.79f && quads[1].uv[3] < 0.81f);
    CHECK(quads[0].color[3] > 0.25f && quads[0].color[3] < 0.26f); /* the veil, as it was given */
}

int main(void) {
    test_glass_is_cut_by_a_second_picture_unless_solid();
    test_a_layer_is_a_blended_quad_of_its_texture();
    test_an_opaque_picture_is_solid_but_for_its_corners();
    test_which_quads_are_solid_and_how_runs_end();
    test_quads_join_a_batch_until_something_changes();
    test_a_quad_carries_what_the_shader_reads();
    test_clips_and_empty_things();
    test_a_full_list_counts_what_it_drops();
    return failures != 0;
}
