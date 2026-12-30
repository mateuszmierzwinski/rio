/* zoom: the steps and their ends, the picture's pixel under a window point
 * and back at several zooms, a zoom keeping the place under the pointer,
 * and the drawing: picture pixels, checks under what is see-through, the
 * colour around, the selection's edge, and nothing outside the clip. Also
 * that the picture viewer's view.h, which this builds on, places a picture
 * at 12.5% and at 1600% (zooms it never sets itself). */
#include "zoom.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define SENTINEL 0x12345678u
#define AROUND 0xff202020u

static const struct canvas_rect space = {100, 50, 400, 300};

static struct view view_at(int32_t w, int32_t h, uint32_t zoom) {
    return (struct view){w, h, zoom, 0, 0};
}

static void test_steps(void) {
    CHECK(zoom_step(1000, 1) == 1500 && zoom_step(1000, -1) == 667 && zoom_step(1001, -1) == 1000 && zoom_step(999, 1) == 1000);
    CHECK(zoom_step(ZOOM_MOST, 1) == ZOOM_MOST && zoom_step(ZOOM_LEAST, -1) == ZOOM_LEAST);
    CHECK(zoom_step(12000, 1) == ZOOM_MOST && zoom_step(250, -1) == ZOOM_LEAST);
    CHECK(zoom_step(0, -1) == ZOOM_LEAST && zoom_step(0, 1) == ZOOM_LEAST && zoom_step(UINT32_MAX, 1) == ZOOM_MOST);
    CHECK(ZOOM_LEAST == 125u && ZOOM_MOST == 16000u); /* 12.5% and 1600% */
}

static void test_every_step_is_reached(void) {
    uint32_t zoom = ZOOM_LEAST, steps = 0;
    while (zoom_step(zoom, 1) != zoom) {
        CHECK(zoom_step(zoom_step(zoom, 1), -1) == zoom); /* out again is where it was */
        zoom = zoom_step(zoom, 1), steps++;
    }
    CHECK(zoom == ZOOM_MOST && steps == 13);
}

static void test_fitting(void) {
    CHECK(zoom_fitting(200, 100, space) == 1000); /* smaller than the space: not enlarged */
    CHECK(zoom_fitting(400, 300, space) == 1000 && zoom_fitting(401, 300, space) == 667);
    CHECK(zoom_fitting(800, 600, space) == 500 && zoom_fitting(1600, 100, space) == 250);
    CHECK(zoom_fitting(8192, 8192, space) == ZOOM_LEAST); /* too large at any step: the least */
}

static void test_the_viewer_places_any_zoom(void) {
    struct view small = view_at(800, 800, ZOOM_LEAST), large = view_at(10, 10, ZOOM_MOST);
    struct canvas_rect drawn = view_drawn(&small, space);
    CHECK(drawn.w == 100 && drawn.h == 100 && drawn.x == 250 && drawn.y == 150); /* in the middle */
    drawn = view_drawn(&large, space);
    CHECK(drawn.w == 160 && drawn.h == 160);
    large = view_at(100, 100, ZOOM_MOST);
    large.pan_x = 99999;
    view_clamp(&large, space);
    CHECK(large.pan_x == 1600 - 400 && view_drawn(&large, space).x == 100 - 1200);
}

static void test_window_to_picture(void) {
    struct view v = view_at(200, 100, 1000);
    struct draw_point at = {-7, -7};
    CHECK(zoom_to_picture(&v, space, 200, 150, &at) && at.x == 0 && at.y == 0); /* centred: its corner is at (200, 150) */
    CHECK(zoom_to_picture(&v, space, 399, 249, &at) && at.x == 199 && at.y == 99);
    CHECK(!zoom_to_picture(&v, space, 199, 150, &at) && at.x == -1 && at.y == 0); /* outside, and still told where */
    CHECK(!zoom_to_picture(&v, space, 400, 250, &at) && at.x == 200 && at.y == 100);
    v.zoom = 2000; /* 400 x 200 drawn: two window pixels a picture pixel */
    CHECK(zoom_to_picture(&v, space, 100, 100, &at) && at.x == 0 && at.y == 0);
    CHECK(zoom_to_picture(&v, space, 101, 101, &at) && at.x == 0 && at.y == 0);
    CHECK(zoom_to_picture(&v, space, 102, 102, &at) && at.x == 1 && at.y == 1);
    CHECK(!zoom_to_picture(&v, space, 97, 99, &at) && at.x == -2 && at.y == -1); /* rounded down below 0 too */
    v.zoom = 500; /* 100 x 50 drawn: a window pixel is two picture pixels */
    CHECK(zoom_to_picture(&v, space, 250, 175, &at) && at.x == 0 && at.y == 0);
    CHECK(zoom_to_picture(&v, space, 251, 176, &at) && at.x == 2 && at.y == 2);
    v = view_at(0, 0, 1000);
    at = (struct draw_point){-7, -7};
    CHECK(!zoom_to_picture(&v, space, 200, 150, &at) && at.x == -7); /* no picture */
    v = view_at(200, 100, 1000);
    CHECK(!zoom_to_picture(&v, (struct canvas_rect){0, 0, 0, 0}, 0, 0, &at) && at.x == -7);
}

static void test_picture_to_window(void) {
    struct view v = view_at(200, 100, 1000);
    struct canvas_rect r = zoom_to_window(&v, space, (struct canvas_rect){10, 10, 5, 5});
    CHECK(r.x == 209 && r.y == 159 && r.w == 8 && r.h == 8); /* the part, and a pixel around it for the outline */
    r = zoom_to_window(&v, space, (struct canvas_rect){0, 0, 200, 100});
    CHECK(r.x == 199 && r.y == 149 && r.w == 203 && r.h == 103);
    v.zoom = 4000; /* 800 x 400: more than the space holds */
    r = zoom_to_window(&v, space, (struct canvas_rect){0, 0, 200, 100});
    CHECK(r.x == 100 && r.y == 50 && r.w == 400 && r.h == 300); /* clipped to the space */
    CHECK(zoom_to_window(&v, space, (struct canvas_rect){0, 0, 0, 5}).w == 0);
    CHECK(zoom_to_window(&v, space, (struct canvas_rect){199, 99, 1, 1}).w == 0); /* out of sight at this pan */
}

static void test_a_zoom_keeps_the_place_under_the_pointer(void) {
    struct view v = view_at(400, 300, 1000);
    struct draw_point before, after;
    CHECK(zoom_to_picture(&v, space, 400, 250, &before)); /* picture pixel (300, 200) */
    zoom_set(&v, space, 4000, 400, 250);
    CHECK(v.zoom == 4000 && zoom_to_picture(&v, space, 400, 250, &after) && after.x == before.x && after.y == before.y);
    zoom_set(&v, space, 16000, 400, 250);
    CHECK(zoom_to_picture(&v, space, 400, 250, &after) && after.x == before.x && after.y == before.y);
    zoom_set(&v, space, 99999, 100, 50);
    CHECK(v.zoom == ZOOM_MOST);
    zoom_set(&v, space, 1, 100, 50);
    CHECK(v.zoom == ZOOM_LEAST && v.pan_x == 0 && v.pan_y == 0); /* it fits again: nothing is hidden */
    zoom_set(&v, space, 2000, 100, 50); /* about the space's corner: the picture's own corner stays there */
    CHECK(zoom_to_picture(&v, space, 100, 50, &after) && after.x == 0 && after.y == 0);
}

/* A 2 x 2 picture: opaque red, wholly see-through; half-seen blue, opaque white. */
static const uint32_t four[4] = {0xffff0000u, 0x00000000u, 0x800000ffu, 0xffffffffu};

/* The picture drawn at 400% (8 x 8) in a 16 x 16 space at (2, 2) of a 20 x 20 canvas of sentinels. */
static void draw_four(uint32_t px[400], const struct selection *selection, struct canvas_rect clip) {
    struct canvas out = {px, 20, 20, 20};
    struct zoom_scene scene = {view_at(2, 2, 4000), {2, 2, 16, 16}, four, selection, AROUND};
    for (int i = 0; i < 400; i++) {
        px[i] = SENTINEL;
    }
    CHECK(zoom_draw(&out, &scene, clip));
}

static void test_drawing(void) {
    uint32_t px[400];
    draw_four(px, NULL, (struct canvas_rect){0, 0, 20, 20});
    CHECK(px[0] == SENTINEL && px[1 * 20 + 10] == SENTINEL && px[18 * 20 + 18] == SENTINEL); /* outside the space: untouched */
    CHECK(px[2 * 20 + 2] == AROUND && px[5 * 20 + 5] == AROUND && px[14 * 20 + 14] == AROUND && px[17 * 20 + 17] == AROUND);
    CHECK(px[6 * 20 + 6] == 0xffff0000u && px[9 * 20 + 9] == 0xffff0000u); /* the picture begins at (6, 6) */
    CHECK(px[10 * 20 + 10] == 0xffffffffu && px[13 * 20 + 13] == 0xffffffffu);
    CHECK(px[6 * 20 + 10] == 0xffffffffu || px[6 * 20 + 10] == 0xffc8ccd2u); /* see-through: one of the checks' two colours */
    CHECK((px[6 * 20 + 10] & 0xff000000u) == 0xff000000u && px[6 * 20 + 10] != px[6 * 20 + 6]);
    CHECK((px[10 * 20 + 6] >> 24) == 0xffu && (px[10 * 20 + 6] & 0xffu) > 0xc0u && ((px[10 * 20 + 6] >> 16) & 0xffu) < 0x90u); /* blue over a check */
}

static void test_the_clip(void) {
    uint32_t px[400];
    draw_four(px, NULL, (struct canvas_rect){6, 6, 2, 1});
    CHECK(px[6 * 20 + 6] == 0xffff0000u && px[6 * 20 + 7] == 0xffff0000u);
    CHECK(px[6 * 20 + 8] == SENTINEL && px[7 * 20 + 6] == SENTINEL && px[6 * 20 + 5] == SENTINEL);
    draw_four(px, NULL, (struct canvas_rect){-50, -50, 10, 10}); /* nothing of it in the space */
    draw_four(px, NULL, (struct canvas_rect){0, 0, 0, 0});
    CHECK(px[6 * 20 + 6] == SENTINEL);
    draw_four(px, NULL, (struct canvas_rect){-1000, -1000, 5000, 5000}); /* larger than the canvas */
    CHECK(px[6 * 20 + 6] == 0xffff0000u && px[0] == SENTINEL && px[399] == SENTINEL);
}

static bool is_a_dash(uint32_t pixel) {
    return pixel == 0xff000000u || pixel == 0xffffffffu;
}

static void test_the_selections_edge(void) {
    uint32_t px[400];
    struct selection s;
    CHECK(select_begin(&s, 2, 2));
    draw_four(px, &s, (struct canvas_rect){0, 0, 20, 20}); /* nothing selected: no edge */
    CHECK(px[6 * 20 + 6] == 0xffff0000u);
    CHECK(select_rect(&s, (struct draw_point){0, 0}, (struct draw_point){0, 0}, SELECT_REPLACE));
    draw_four(px, &s, (struct canvas_rect){0, 0, 20, 20});
    for (int32_t i = 6; i < 10; i++) { /* the red pixel's four window pixels a side: its rim is the edge */
        CHECK(is_a_dash(px[6 * 20 + i]) && is_a_dash(px[9 * 20 + i]) && is_a_dash(px[i * 20 + 6]) && is_a_dash(px[i * 20 + 9]));
    }
    CHECK(px[7 * 20 + 7] == 0xffff0000u && px[8 * 20 + 8] == 0xffff0000u); /* its inside is the picture */
    CHECK(px[10 * 20 + 10] == 0xffffffffu && px[5 * 20 + 6] == AROUND);    /* and so is what is not selected */
    select_all(&s);
    draw_four(px, &s, (struct canvas_rect){0, 0, 20, 20});
    CHECK(is_a_dash(px[6 * 20 + 6]) && is_a_dash(px[13 * 20 + 13]) && px[9 * 20 + 9] == 0xffff0000u); /* only the picture's own rim */
    select_end(&s);
}

int main(void) {
    RUN(test_steps);
    RUN(test_every_step_is_reached);
    RUN(test_fitting);
    RUN(test_the_viewer_places_any_zoom);
    RUN(test_window_to_picture);
    RUN(test_picture_to_window);
    RUN(test_a_zoom_keeps_the_place_under_the_pointer);
    RUN(test_drawing);
    RUN(test_the_clip);
    RUN(test_the_selections_edge);
    return check_failures != 0;
}
