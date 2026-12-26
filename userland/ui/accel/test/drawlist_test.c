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

int main(void) {
    test_quads_join_a_batch_until_something_changes();
    test_a_quad_carries_what_the_shader_reads();
    test_clips_and_empty_things();
    test_a_full_list_counts_what_it_drops();
    return failures != 0;
}
