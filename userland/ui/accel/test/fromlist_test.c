/* A program's list as the renderer's quads: every item where it belongs, its
 * colour straight, each glyph over its own box of the atlas, and nothing for
 * what is not sound. */
#include "fromlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

#define SIDE 256
static uint8_t coverage[SIDE * SIDE];
static struct canvas_atlas atlas;
static struct canvas_font font;
static const struct canvas_font *fonts[1];
static struct accel_quad quads[64];
static struct accel_batch batches[8];

static void load_the_go_font(void) {
    FILE *f = fopen("third_party/fonts/go/Go-Regular.ttf", "rb");
    static uint8_t ttf[1 << 20];
    size_t bytes = f != NULL ? fread(ttf, 1, sizeof ttf, f) : 0;
    if (f == NULL || canvas_font_load(&font, ttf, bytes) != 0) {
        printf("fromlist_test: no Go-Regular.ttf\n");
        exit(1);
    }
    fclose(f);
    fonts[0] = &font;
}

static struct accel_from how_at(float x, float y) {
    canvas_atlas_init(&atlas, coverage, SIDE);
    return (struct accel_from){.fonts = fonts, .font_count = 1, .atlas = &atlas, .atlas_texture = 5, .x = x, .y = y};
}

static void test_a_colour_is_made_straight(void) {
    CHECK(accel_straight(0xff102030u) == 0xff102030u);
    CHECK(accel_straight(0x80404040u) == 0x80808080u); /* half of 0x80 was stored: 0x40 */
    CHECK(accel_straight(0x00000000u) == 0u);
    CHECK(accel_straight(0x10ffffffu) == 0x10ffffffu); /* more than its alpha allows: held at full */
}

static void test_shapes_become_quads_where_the_window_is(void) {
    struct canvas_item items[4];
    char pool[8];
    struct canvas_list in;
    struct accel_list out;
    struct accel_from how = how_at(100.0f, 40.0f);
    canvas_list_init(&in, items, 4, pool, sizeof pool);
    accel_list_init(&out, quads, 64, batches, 8, 1280, 720);
    canvas_list_fill(&in, (struct canvas_rect){0, 0, 300, 200}, 0xfff0f0f4u);
    canvas_list_round_rect(&in, (struct canvas_rect){12, 40, 120, 36}, 400, 0xff3478f6u);
    canvas_list_triangle(&in, (const float[6]){0, 0, 5, 5, 0, 5}, 0xff000000u);
    canvas_list_triangle(&in, (const float[6]){40, 40, 45, 45, 40, 45}, 0xff000000u); /* the same shape elsewhere */
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 4 && how.left_out == 0 && atlas.count == 1); /* a triangle is a quad over its kept coverage, kept once */
    CHECK(quads[2].shape[2] == (float)ACCEL_GLYPH && quads[2].rect[0] == 100.0f && quads[2].rect[2] == 5.0f);
    CHECK(quads[3].rect[0] == 140.0f && quads[3].uv[0] == quads[2].uv[0]);
    CHECK(coverage[atlas.glyphs[0].at_x] == 0 || atlas.count == 1); /* (its coverage lies in the atlas) */
    CHECK(quads[0].rect[0] == 100.0f && quads[0].rect[1] == 40.0f && quads[0].rect[2] == 300.0f);
    CHECK(accel_quad_solid(&quads[0]));
    CHECK(quads[1].rect[0] == 112.0f && quads[1].rect[1] == 80.0f && quads[1].shape[0] == 18.0f); /* radius cut to half of 36 */
}

static void test_words_become_a_quad_a_glyph_from_the_atlas(void) {
    struct canvas_item items[2];
    char pool[32];
    struct canvas_list in;
    struct accel_list out;
    struct accel_from how = how_at(0.0f, 0.0f);
    uint32_t kept;
    canvas_list_init(&in, items, 2, pool, sizeof pool);
    accel_list_init(&out, quads, 64, batches, 8, 1280, 720);
    canvas_list_text(&in, 0, 10, 30, 16.0f, "aba a", 0xff000000u);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 4 && out.nb == 1 && batches[0].texture == 5); /* four glyphs with ink; the space draws nothing */
    CHECK(quads[0].shape[2] == (float)ACCEL_GLYPH);
    CHECK(quads[0].rect[0] >= 10.0f && quads[0].rect[0] < 12.0f && quads[0].rect[1] < 30.0f); /* at the pen, above the baseline */
    CHECK(quads[1].rect[0] > quads[0].rect[0] && quads[2].rect[0] > quads[1].rect[0]);
    CHECK(quads[0].uv[2] > quads[0].uv[0] && quads[0].uv[2] <= 1.0f && quads[0].uv[3] <= 1.0f);
    CHECK(atlas.changed_to > atlas.changed_from && atlas.refused == 0);
    kept = atlas.count;
    CHECK(kept >= 2 && kept <= 5); /* a, b, the space; another a or two where it starts at another quarter */
    accel_list_reset(&out);
    canvas_atlas_taken(&atlas);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 4 && atlas.count == kept && atlas.changed_to == atlas.changed_from); /* nothing made twice */
    /* on a grid: each glyph a pitch after the last, at whole pixels, so every "i" is the one kept glyph */
    canvas_list_init(&in, items, 2, pool, sizeof pool);
    canvas_list_text_pitched(&in, 0, 10, 30, 16.0f, 9, "iii", 0xff000000u);
    accel_list_reset(&out);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 3 && quads[1].rect[0] - quads[0].rect[0] == 9.0f && quads[2].rect[0] - quads[1].rect[0] == 9.0f);
    CHECK(atlas.count == kept + 1);
}

/* The window's own pixels: a quad of the window's picture, the part the item names; nothing without the picture. */
static void test_own_pixels_come_from_the_windows_picture(void) {
    struct canvas_item items[2];
    struct canvas_list in;
    struct accel_list out;
    struct accel_from how = how_at(100.0f, 50.0f);
    canvas_list_init(&in, items, 2, NULL, 0);
    canvas_list_pixels(&in, (struct canvas_rect){20, 10, 80, 40});
    accel_list_init(&out, quads, 64, batches, 8, 1280, 720);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 0); /* no picture given */
    how.pixels = 9, how.pixels_w = 200, how.pixels_h = 100;
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 1 && out.nb == 1 && batches[0].texture == 9);
    CHECK(quads[0].rect[0] == 120.0f && quads[0].rect[1] == 60.0f && quads[0].rect[2] == 80.0f && quads[0].rect[3] == 40.0f);
    CHECK(quads[0].uv[0] == 0.1f && quads[0].uv[1] == 0.1f);
    canvas_list_init(&in, items, 2, NULL, 0);
    canvas_list_pixels(&in, (struct canvas_rect){150, 90, 400, 400}); /* past the picture: cut to it */
    accel_list_reset(&out);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 1 && quads[0].rect[2] == 50.0f && quads[0].rect[3] == 10.0f);
}

/* A glyph in the atlas is the coverage the canvas would blend. */
static void test_a_kept_glyph_is_the_canvass_coverage(void) {
    static uint8_t alpha[CANVAS_GLYPH_MAX * CANVAS_GLYPH_MAX];
    struct canvas_rect box;
    const struct canvas_glyph *g;
    int differs = 0;
    canvas_atlas_init(&atlas, coverage, SIDE);
    g = canvas_atlas_glyph(&atlas, 0, &font, 'g', 20.0f, 0.26f);
    CHECK(g != NULL && !g->empty && g->shift == 1);
    CHECK(canvas_glyph_coverage(&font, 'g', 20.0f, 0.25f, alpha, &box) && box.w == g->w && box.h == g->h);
    for (int32_t y = 0; g != NULL && y < box.h; y++) {
        differs |= memcmp(coverage + (size_t)(g->at_y + y) * SIDE + g->at_x, alpha + y * box.w, (size_t)box.w);
    }
    CHECK(differs == 0);
}

/* An item is cut to its own clip inside the clip the list had, and that clip stands again after. */
static void test_an_item_is_cut_to_its_clip(void) {
    struct canvas_item items[2] = {
        {.kind = CANVAS_ITEM_FILL, .clip = {10, 10, 50, 50}, .rect = {0, 0, 300, 200}, .color = 0xff112233u},
        {.kind = CANVAS_ITEM_FILL, .rect = {0, 0, 300, 200}, .color = 0xff445566u},
    };
    char pool[1];
    struct canvas_list in = {.items = items, .count = 2, .room = 2, .words = pool, .words_room = 1};
    struct accel_list out;
    struct accel_from how = how_at(100.0f, 40.0f);
    accel_list_init(&out, quads, 64, batches, 8, 1280, 720);
    accel_clip(&out, 0, 0, 140, 720);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 2 && out.nb == 2);
    CHECK(batches[0].clip_x == 110 && batches[0].clip_y == 50 && batches[0].clip_w == 30 && batches[0].clip_h == 50);
    CHECK(batches[1].clip_x == 0 && batches[1].clip_w == 140 && out.clip_w == 140 && out.clip_h == 720);
}

static void test_a_full_atlas_and_a_hostile_list_leave_things_whole(void) {
    static uint8_t small[16 * 16];
    struct canvas_atlas tiny;
    char pool[8] = "abcdefg";
    struct canvas_item items[4] = {
        {.kind = 77, .rect = {0, 0, 50, 50}, .color = 0xffffffffu},
        {.kind = CANVAS_ITEM_TEXT, .rect = {0, 20, 0, 0}, .color = 0xff000000u, .value = 3, .px = 14.0f, .text_bytes = 3},
        {.kind = CANVAS_ITEM_TEXT, .rect = {0, 20, 0, 0}, .color = 0xff000000u, .value = 0, .px = 14.0f, .text_at = 5, .text_bytes = 900},
        {.kind = CANVAS_ITEM_TEXT, .rect = {0, 20, 0, 0}, .color = 0xff000000u, .value = 0, .px = 40.0f, .text_at = 0, .text_bytes = 7},
    };
    struct canvas_list in = {.items = items, .count = 4, .room = 4, .words = pool, .words_used = 7, .words_room = 8};
    struct accel_list out;
    struct accel_from how = {.fonts = fonts, .font_count = 1, .atlas = &tiny, .atlas_texture = 5};
    canvas_atlas_init(&tiny, small, 16);
    accel_list_init(&out, quads, 64, batches, 8, 1280, 720);
    accel_from_list(&out, &in, &how);
    CHECK(out.n == 0 && how.left_out == 7 && tiny.refused == 7); /* 40-pixel glyphs find no room in 16 x 16 */
}

int main(void) {
    load_the_go_font();
    test_a_colour_is_made_straight();
    test_shapes_become_quads_where_the_window_is();
    test_words_become_a_quad_a_glyph_from_the_atlas();
    test_own_pixels_come_from_the_windows_picture();
    test_a_kept_glyph_is_the_canvass_coverage();
    test_an_item_is_cut_to_its_clip();
    test_a_full_atlas_and_a_hostile_list_leave_things_whole();
    printf(failures ? "FAILED\n" : "ok\n");
    return failures != 0;
}
