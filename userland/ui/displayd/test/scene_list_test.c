#include "scene_list.h"

#include <stdlib.h>

#include "check.h"

#define W 320
#define H 200

static uint32_t back_px[W * H], paper_px[W * H], panel_px[40 * H];
static struct canvas back = {back_px, W, H, W}, paper = {paper_px, W, H, W}, panel = {panel_px, 40, H, 40};
static struct scene s;
static struct accel_quad quads[64];
static struct accel_batch batches[32];
static struct accel_list l;

static void fresh(void) {
    scene_close_all(&s);
    scene_init(&s, back, &paper);
    accel_list_init(&l, quads, 64, batches, 32, W, H);
}

/* The wallpaper is one solid quad over the whole screen; a panel on top is a layer after it. */
static void test_the_wallpaper_is_solid_and_the_panel_a_layer(void) {
    struct scene_pictures p = {.wallpaper = 1, .panel = 2};
    fresh();
    s.panel = &panel, s.panel_at = (struct canvas_rect){W - 40, 0, 40, H};
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 2 && accel_quad_solid(&quads[0]) && quads[0].rect[2] == W && quads[0].rect[3] == H);
    CHECK(!accel_quad_solid(&quads[1]) && quads[1].rect[0] == W - 40 && quads[1].rect[2] == 40);
    p.wallpaper = 0;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 1); /* no picture, no quad */
}

/* A window of the server's own: its shadow around it, its glass, its surface, bottom up. */
static void test_a_window_is_its_layers_bottom_up(void) {
    struct scene_pictures p = {.wallpaper = 1};
    uint32_t id, slot = 0;
    fresh();
    id = scene_open(&s, (struct canvas_rect){50, 40, 100, 80});
    CHECK(id != 0);
    while (slot < SCENE_WINDOWS_MAX && s.window[slot].id != id) {
        slot++;
    }
    p.window[slot].shadow = 3, p.window[slot].glass = 4, p.window[slot].surface = 5;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 4);
    CHECK(quads[1].rect[0] == 50 - s.window[slot].shadow_pad && quads[1].rect[2] == 100 + 2 * s.window[slot].shadow_pad);
    CHECK(quads[2].rect[0] == 50 && quads[2].rect[1] == 40 && quads[2].rect[2] == 100 && quads[2].rect[3] == 80);
    CHECK(quads[3].rect[0] == 50 && !accel_quad_solid(&quads[3]));
    CHECK(batches[1].texture == 3 && batches[2].texture == 4 && batches[3].texture == 5);
    scene_hide(&s, id, true);
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 1); /* hidden: on a plane of its own, not composed */
}

/* A window that said its content is drawn from the list, where its pixels would be, cut to the window
 * and to the part of the screen being drawn; without the means to draw lists it is its pixels still. */
static void test_a_said_window_is_its_list(void) {
    static uint8_t coverage[64 * 64];
    static struct canvas_atlas atlas;
    struct canvas_item items[2] = {
        {.kind = CANVAS_ITEM_FILL, .rect = {0, 0, 100, 80}, .color = 0xfff0f0f4u},
        {.kind = CANVAS_ITEM_ROUND_RECT, .rect = {10, 10, 40, 20}, .color = 0xff3478f6u, .value = 6},
    };
    char pool[1];
    struct canvas_list said = {.items = items, .count = 2, .room = 2, .words = pool, .words_room = 1};
    struct accel_from how = {.atlas = &atlas, .atlas_texture = 9};
    struct scene_pictures p = {.wallpaper = 1};
    uint32_t id, slot = 0;
    fresh();
    canvas_atlas_init(&atlas, coverage, 64);
    id = scene_open(&s, (struct canvas_rect){50, 40, 100, 80});
    while (slot < SCENE_WINDOWS_MAX && s.window[slot].id != id) {
        slot++;
    }
    p.window[slot].surface = 5;
    scene_say(&s, id, &said, false);
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 2 && batches[1].texture == 5); /* no means to draw lists: its pixels */
    p.said = &how;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, 120, H}, &l);
    CHECK(l.n == 3 && quads[1].rect[0] == 50.0f && quads[1].rect[1] == 40.0f && quads[1].rect[2] == 100.0f);
    CHECK(quads[2].rect[0] == 60.0f && quads[2].rect[1] == 50.0f && quads[2].shape[0] == 6.0f);
    CHECK(batches[1].clip_x == 50 && batches[1].clip_w == 70 && batches[1].clip_y == 40 && batches[1].clip_h == 80);
    CHECK(l.clip_x == 0 && l.clip_w == 120); /* the frame's clip stands again */
    scene_say(&s, id, NULL, false);
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 2 && batches[1].texture == 5);
    /* A window whose program drew nothing: its pixels are made from the list when a processor wants them, once. */
    CHECK(!scene_has_unpainted(&s));
    scene_say(&s, id, &said, true);
    CHECK(scene_has_unpainted(&s) && canvas_get(&s.window[slot].surface, 2, 2) != 0xfff0f0f4u);
    CHECK(scene_paint_said(&s) == 1 && !scene_has_unpainted(&s));
    CHECK(canvas_get(&s.window[slot].surface, 2, 2) == 0xfff0f0f4u && canvas_get(&s.window[slot].surface, 30, 20) == 0xff3478f6u);
    CHECK(scene_paint_said(&s) == 0);
    scene_say(&s, id, NULL, true);
    CHECK(!scene_has_unpainted(&s)); /* nothing said: nothing owed */
}

/* A said window under a tab: its body's three rectangles from the list, and each round corner from the
 * fills that cover it, as a rounded square cut to the corner. */
static void test_a_said_bodys_corners_are_round(void) {
    static uint32_t px[200 * 150];
    static uint8_t coverage[64 * 64];
    static struct canvas_atlas atlas;
    struct canvas_item items[2];
    struct canvas_list said;
    struct accel_from how = {.atlas = &atlas, .atlas_texture = 9};
    struct scene_pictures p = {.wallpaper = 1, .said = &how};
    struct canvas surface = {px, 200, 150, 200};
    uint32_t id, rounds = 0, slot = 0;
    fresh();
    canvas_atlas_init(&atlas, coverage, 64);
    canvas_list_init(&said, items, 2, NULL, 0);
    canvas_list_fill(&said, (struct canvas_rect){0, 24, 200, 126}, 0xfff0f0f4u);
    canvas_list_fill(&said, (struct canvas_rect){150, 100, 10, 10}, 0xff102030u); /* in no corner */
    id = scene_open_on(&s, (struct canvas_rect){40, 30, 200, 150}, surface, true);
    scene_set_tab(&s, id, (struct canvas_tab){.width = 80, .height = 24, .flare = 12, .corner = 8});
    scene_say(&s, id, &said, false);
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    for (uint32_t i = 0; i < l.n; i++) {
        rounds += quads[i].shape[0] == (float)s.radius && quads[i].rect[2] == (float)(2 * s.radius) ? 1u : 0u;
    }
    CHECK(s.radius > 0 && rounds == 3);
    /* drawn from its pixels, the corners are its picture's, as rounded layers of the long shader */
    scene_say(&s, id, NULL, false);
    while (slot < SCENE_WINDOWS_MAX && s.window[slot].id != id) {
        slot++;
    }
    p.window[slot].surface = 7;
    rounds = 0;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    for (uint32_t i = 0; i < l.n; i++) {
        bool corner = quads[i].shape[0] == (float)s.radius && quads[i].shape[2] == (float)ACCEL_LAYER;
        rounds += corner && accel_quad_paints(&quads[i]) == ACCEL_PAINTS_SHAPES ? 1u : 0u;
    }
    CHECK(rounds == 3);
}

/* An opaque program's surface is a solid quad: what is under it is shed. */
static void test_an_opaque_surface_is_solid(void) {
    static uint32_t px[100 * 80];
    struct scene_pictures p = {.wallpaper = 1};
    struct canvas surface = {px, 100, 80, 100};
    uint32_t id, slot = 0;
    fresh();
    id = scene_open_on(&s, (struct canvas_rect){10, 10, 100, 80}, surface, false);
    CHECK(id != 0 && scene_show(&s, id, surface, true, (struct canvas_rect){0, 0, 100, 80}) == 0);
    while (slot < SCENE_WINDOWS_MAX && s.window[slot].id != id) {
        slot++;
    }
    p.window[slot].surface = 7;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 2 && accel_quad_solid(&quads[1]) && quads[1].rect[2] == 100 && quads[1].uv[2] == 1.0f);
}

/* With patches only, a window's glass is glass quads of its patch and shape, and nothing of the whole glass. */
static void test_glass_made_by_the_renderer(void) {
    struct scene_pictures p = {.wallpaper = 1};
    uint32_t id, slot = 0;
    fresh();
    scene_patches_only(&s, true);
    id = scene_open(&s, (struct canvas_rect){50, 40, 100, 80});
    while (slot < SCENE_WINDOWS_MAX && s.window[slot].id != id) {
        slot++;
    }
    p.window[slot].glass = 4;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n == 1); /* no patch yet: no glass, and never the whole one */
    CHECK(scene_prepare(&s) > 0 && s.window[slot].patch.px != NULL && s.window[slot].patch.width <= 64);
    p.window[slot].patch = 8, p.window[slot].shape = 9;
    accel_list_reset(&l), scene_list(&s, &p, (struct canvas_rect){0, 0, W, H}, &l);
    CHECK(l.n >= 2 && accel_quad_paints(&quads[1]) == ACCEL_PAINTS_GLASS && batches[1].texture == 8 &&
          batches[1].mask == 9);
    CHECK(quads[1].rect[0] == 50 && quads[1].rect[2] == 100);
    scene_patches_only(&s, false);
}

/* Two damaged parts: the scene twice, each clipped to its part. */
static void test_each_damaged_part_has_its_own_clip(void) {
    struct scene_pictures p = {.wallpaper = 1};
    fresh();
    accel_list_reset(&l);
    scene_list(&s, &p, (struct canvas_rect){0, 0, 32, 32}, &l);
    scene_list(&s, &p, (struct canvas_rect){200, 100, 64, 32}, &l);
    CHECK(l.n == 2 && l.nb == 2 && batches[0].clip_w == 32 && batches[1].clip_x == 200 && batches[1].clip_w == 64);
}

int main(void) {
    RUN(test_each_damaged_part_has_its_own_clip);
    RUN(test_glass_made_by_the_renderer);
    RUN(test_the_wallpaper_is_solid_and_the_panel_a_layer);
    RUN(test_a_window_is_its_layers_bottom_up);
    RUN(test_a_said_window_is_its_list);
    RUN(test_an_opaque_surface_is_solid);
    RUN(test_a_said_bodys_corners_are_round);
    return check_failures != 0;
}
