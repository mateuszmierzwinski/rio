/* tools: the brush's tip and strokes as cover, ink put on through the cover
 * and the selection against pixels worked out by hand, the bucket, the
 * gradient, moving, cutting out and putting back — and that nothing is
 * changed outside the selection or the layer, wherever the points are. */
#include "tools.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

#define RED 0xffff0000u
#define GREEN 0xff00ff00u
#define BLUE 0xff0000ffu
#define W 12
#define H 10

static uint32_t cover_px[W * H];

static struct canvas blank_cover(void) {
    memset(cover_px, 0, sizeof cover_px);
    return (struct canvas){cover_px, W, H, W};
}

static uint32_t covered(const struct canvas *c, int32_t x, int32_t y) {
    return c->px[y * c->stride + x];
}

static struct draw_point at(int32_t x, int32_t y) {
    return (struct draw_point){x, y};
}

static void test_the_tip(void) {
    struct canvas c = blank_cover();
    struct tools_brush one = {1, 100}, three = {3, 100}, soft = {9, 0}, wide = {100000, 100}, none = {-4, 100};
    tools_dab(&c, at(5, 5), &one);
    CHECK(covered(&c, 5, 5) == 255u && covered(&c, 4, 5) == 0u && covered(&c, 5, 6) == 0u && covered(&c, 6, 6) == 0u);
    tools_dab(&c, at(2, 2), &none); /* a size below 1 is 1 */
    CHECK(covered(&c, 2, 2) == 255u && covered(&c, 3, 2) == 0u);
    c = blank_cover();
    tools_dab(&c, at(5, 5), &three); /* three across and hard: a block of nine */
    CHECK(covered(&c, 4, 4) == 255u && covered(&c, 6, 6) == 255u && covered(&c, 5, 4) == 255u);
    CHECK(covered(&c, 7, 5) == 0u && covered(&c, 5, 3) == 0u);
    c = blank_cover();
    tools_dab(&c, at(5, 5), &soft); /* soft: all at the middle, less and less outward, none past the edge */
    CHECK(covered(&c, 5, 5) == 255u && covered(&c, 6, 5) < 255u && covered(&c, 7, 5) < covered(&c, 6, 5));
    CHECK(covered(&c, 9, 5) < covered(&c, 8, 5) && covered(&c, 9, 5) > 0u && covered(&c, 10, 5) == 0u);
    CHECK(covered(&c, 6, 5) == covered(&c, 4, 5) && covered(&c, 5, 6) == covered(&c, 6, 5)); /* the same all round */
    tools_dab(&c, at(5, 5), &one); /* cover is only ever raised */
    CHECK(covered(&c, 6, 5) > 0u);
    c = blank_cover();
    tools_dab(&c, at(0, 0), &wide); /* wider than the widest is the widest: it covers this whole canvas */
    CHECK(covered(&c, W - 1, H - 1) == 255u);
}

static void test_the_tip_outside(void) {
    struct canvas c = blank_cover();
    struct tools_brush three = {3, 100};
    tools_dab(&c, at(-1, 5), &three); /* partly in */
    CHECK(covered(&c, 0, 5) == 255u && covered(&c, 1, 5) == 0u);
    c = blank_cover();
    tools_dab(&c, at(-50, 5), &three);
    tools_dab(&c, at(INT32_MIN, INT32_MIN), &three);
    tools_dab(&c, at(INT32_MAX, INT32_MAX), &three);
    tools_dab(&c, at(5, INT32_MAX), &three);
    for (int i = 0; i < W * H; i++) {
        CHECK(cover_px[i] == 0u);
    }
}

static void test_a_stroke(void) {
    struct canvas c = blank_cover();
    struct tools_brush one = {1, 100}, eight = {8, 100};
    tools_stroke(&c, at(2, 5), at(9, 5), &one);
    for (int32_t x = 0; x < W; x++) {
        CHECK(covered(&c, x, 5) == (x >= 2 && x <= 9 ? 255u : 0u) && covered(&c, x, 4) == 0u);
    }
    c = blank_cover();
    tools_stroke(&c, at(1, 1), at(8, 8), &one); /* a slope: every step of it */
    for (int32_t i = 1; i <= 8; i++) {
        CHECK(covered(&c, i, i) == 255u);
    }
    c = blank_cover();
    tools_stroke(&c, at(3, 3), at(3, 3), &one); /* no length: one dab */
    CHECK(covered(&c, 3, 3) == 255u && covered(&c, 4, 3) == 0u);
    c = blank_cover();
    tools_stroke(&c, at(2, 5), at(9, 5), &eight); /* a wide tip leaves no gap along the middle */
    for (int32_t x = 2; x <= 9; x++) {
        CHECK(covered(&c, x, 5) == 255u);
    }
    tools_stroke(&c, at(INT32_MIN, INT32_MIN), at(INT32_MAX, INT32_MAX), &one); /* ends, and is bounded */
    tools_stroke(&c, at(INT32_MAX, 0), at(INT32_MIN, 0), &eight);
}

static void test_what_was_touched(void) {
    struct canvas_rect r = tools_touched(W, H, at(5, 5), at(5, 5), 1);
    CHECK(r.x == 3 && r.y == 3 && r.w == 5 && r.h == 5);
    r = tools_touched(W, H, at(8, 1), at(2, 6), 4); /* either order; clipped to the layer */
    CHECK(r.x == 0 && r.y == 0 && r.w == W && r.h == H);
    r = tools_touched(W, H, at(0, 0), at(1, 1), 1);
    CHECK(r.x == 0 && r.y == 0 && r.w == 4 && r.h == 4);
    CHECK(tools_touched(W, H, at(-50, -50), at(-40, -40), 3).w == 0);
    CHECK(tools_touched(W, H, at(INT32_MAX, INT32_MAX), at(INT32_MAX, INT32_MAX), 200).w == 0);
    r = tools_touched(W, H, at(INT32_MIN, INT32_MIN), at(INT32_MAX, INT32_MAX), 200);
    CHECK(r.x == 0 && r.y == 0 && r.w == W && r.h == H);
}

/* A 4 x 1 layer of opaque blue with a cover of 0, 255, 128, 255 and only the first three pixels selected. */
static void apply_on_a_row(const struct tools_ink *ink, uint32_t out[4]) {
    static const uint32_t before[4] = {BLUE, BLUE, BLUE, BLUE};
    uint32_t cover[4] = {0, 255, 128, 255};
    struct canvas c = {cover, 4, 1, 4};
    struct selection s;
    struct tools_target t = {out, before, 4, 1, &s};
    CHECK(select_begin(&s, 4, 1) && select_rect(&s, at(0, 0), at(2, 0), SELECT_REPLACE));
    memset(out, 0x55, 4 * sizeof *out);
    tools_apply(&t, &c, (struct canvas_rect){-10, -10, 100, 100}, ink); /* a part larger than the layer is clipped */
    select_end(&s);
}

static void test_ink_through_cover_and_selection(void) {
    struct tools_ink red = {RED, 100, false}, faint = {RED, 50, false}, glassy = {0x80ff0000u, 100, false};
    struct tools_ink rubber = {0, 100, true}, nothing = {RED, 0, false}, strong = {RED, 5000, false};
    uint32_t out[4];
    apply_on_a_row(&red, out);
    CHECK(out[0] == BLUE && out[1] == RED && out[2] == 0xff80007fu && out[3] == BLUE); /* [3] is covered but not selected */
    apply_on_a_row(&faint, out);
    CHECK(out[1] == 0xff80007fu && out[2] == 0xff4000bfu); /* 255 at 50% is 128; 128 at 50% is 64: red 64.25, blue 190.75 */
    apply_on_a_row(&glassy, out);
    CHECK(out[1] == 0xff80007fu); /* the colour's own alpha counts the same way */
    apply_on_a_row(&rubber, out);
    CHECK(out[0] == BLUE && out[1] == 0u && out[2] == 0x7f0000ffu && out[3] == BLUE); /* 255 x 127 / 255 left */
    apply_on_a_row(&nothing, out);
    CHECK(out[1] == BLUE && out[2] == BLUE);
    apply_on_a_row(&strong, out);
    CHECK(out[1] == RED); /* an opacity past the most is the most */
}

static void test_apply_keeps_to_its_part(void) {
    uint32_t before[W * H], px[W * H];
    struct canvas c = blank_cover();
    struct selection s;
    struct tools_target t = {px, before, W, H, &s};
    struct tools_ink red = {RED, 100, false};
    for (int i = 0; i < W * H; i++) {
        before[i] = BLUE, px[i] = GREEN, cover_px[i] = 255;
    }
    CHECK(select_begin(&s, W, H));
    tools_apply(&t, &c, (struct canvas_rect){2, 3, 4, 2}, &red);
    for (int32_t y = 0; y < H; y++) {
        for (int32_t x = 0; x < W; x++) {
            bool in = x >= 2 && x < 6 && y >= 3 && y < 5;
            CHECK(px[y * W + x] == (in ? RED : GREEN)); /* outside the part nothing is written at all */
        }
    }
    tools_apply(&t, &c, (struct canvas_rect){0, 0, 0, 0}, &red);
    tools_apply(&t, &c, (struct canvas_rect){W, H, 5, 5}, &red);
    CHECK(px[0] == GREEN && px[W * H - 1] == GREEN);
    select_end(&s);
}

/* A 4 x 4 layer: the left half red, the right half see-through. */
static void half_red(uint32_t before[16], uint32_t px[16]) {
    for (int i = 0; i < 16; i++) {
        before[i] = px[i] = i % 4 < 2 ? RED : 0u;
    }
}

static void test_the_bucket(void) {
    uint32_t before[16], px[16];
    struct selection s;
    struct tools_target t = {px, before, 4, 4, &s};
    struct tools_ink green = {GREEN, 100, false};
    half_red(before, px);
    CHECK(select_begin(&s, 4, 4) && tools_bucket(&t, at(0, 0), 0, &green) == 8);
    CHECK(px[0] == GREEN && px[1] == GREEN && px[2] == 0u && px[13] == GREEN && px[15] == 0u);
    half_red(before, px);
    CHECK(tools_bucket(&t, at(3, 3), 0, &green) == 8 && px[3] == GREEN && px[0] == RED); /* the see-through half */
    half_red(before, px);
    CHECK(tools_bucket(&t, at(0, 0), 255, &green) == 16 && px[2] == GREEN && px[15] == GREEN);
    half_red(before, px);
    CHECK(tools_bucket(&t, at(4, 0), 255, &green) == 0 && tools_bucket(&t, at(0, -1), 255, &green) == 0 && px[0] == RED);
    CHECK(select_rect(&s, at(0, 0), at(3, 0), SELECT_REPLACE));
    CHECK(tools_bucket(&t, at(0, 0), 0, &green) == 8); /* the flood reaches all the red; only the selected row takes the ink */
    CHECK(px[0] == GREEN && px[1] == GREEN && px[2] == 0u && px[4] == RED && px[5] == RED);
    half_red(before, px);
    CHECK(tools_bucket(&t, at(0, 2), 0, &green) == 0 && px[8] == RED); /* begun outside the selection: nothing */
    select_end(&s);
}

static void test_between_two_colours(void) {
    CHECK(tools_between(0xff000000u, 0xffffffffu, 0) == 0xff000000u);
    CHECK(tools_between(0xff000000u, 0xffffffffu, 256) == 0xffffffffu && tools_between(0xff000000u, 0xffffffffu, 9999) == 0xffffffffu);
    CHECK(tools_between(0xff000000u, 0xffffffffu, 128) == 0xff808080u);
    CHECK(tools_between(0xff000000u, 0xffffffffu, 64) == 0xff404040u);
    CHECK(tools_between(0xffff0000u, 0x000000ffu, 128) == 0x80800080u); /* alpha goes along */
    CHECK(tools_between(0x12345678u, 0x12345678u, 77) == 0x12345678u);
}

static void test_the_gradient(void) {
    uint32_t before[5] = {0, 0, 0, 0, 0}, px[5] = {0, 0, 0, 0, 0};
    struct selection s;
    struct tools_target t = {px, before, 5, 1, &s};
    struct tools_ink black = {0xff000000u, 100, false}, half = {0xff000000u, 50, false};
    CHECK(select_begin(&s, 5, 1));
    tools_gradient(&t, at(0, 0), at(4, 0), 0xffffffffu, &black);
    CHECK(px[0] == 0xff000000u && px[1] == 0xff404040u && px[2] == 0xff808080u); /* 255 x 64 / 256 = 63.75 */
    CHECK(px[3] == 0xffbfbfbfu && px[4] == 0xffffffffu);                         /* 255 x 192 / 256 = 191.25 */
    tools_gradient(&t, at(1, 0), at(3, 0), 0xffffffffu, &black); /* before a it is the first colour, past b the second */
    CHECK(px[0] == 0xff000000u && px[1] == 0xff000000u && px[2] == 0xff808080u && px[3] == 0xffffffffu && px[4] == 0xffffffffu);
    tools_gradient(&t, at(2, 0), at(2, 0), 0xffffffffu, &black); /* no length: all the first colour */
    CHECK(px[0] == 0xff000000u && px[4] == 0xff000000u);
    tools_gradient(&t, at(0, 0), at(4, 0), 0xffffffffu, &half);
    CHECK(px[0] == 0x80000000u && px[4] == 0x80ffffffu); /* at half opacity over nothing */
    tools_gradient(&t, at(INT32_MIN, INT32_MIN), at(INT32_MAX, INT32_MAX), 0xffffffffu, &black);
    CHECK(px[2] == 0xff808080u); /* a line from one end of the numbers to the other passes its middle here */
    memset(px, 0, sizeof px);
    CHECK(select_rect(&s, at(2, 0), at(2, 0), SELECT_REPLACE));
    tools_gradient(&t, at(0, 0), at(4, 0), 0xffffffffu, &black);
    CHECK(px[0] == 0u && px[1] == 0u && px[2] == 0xff808080u && px[3] == 0u && px[4] == 0u);
    select_end(&s);
}

static void test_moving(void) {
    const uint32_t before[4] = {RED, GREEN, 0, 0};
    uint32_t px[4] = {0};
    struct selection s;
    struct tools_target t = {px, before, 4, 1, &s};
    CHECK(select_begin(&s, 4, 1));
    tools_move(&t, 2, 0); /* nothing selected: the whole layer */
    CHECK(px[0] == 0u && px[1] == 0u && px[2] == RED && px[3] == GREEN);
    tools_move(&t, 3, 0); /* what leaves is lost */
    CHECK(px[0] == 0u && px[2] == 0u && px[3] == RED);
    tools_move(&t, -1, 0);
    CHECK(px[0] == GREEN && px[1] == 0u && px[2] == 0u);
    tools_move(&t, 0, 0);
    CHECK(memcmp(px, before, sizeof px) == 0);
    tools_move(&t, 0, 1);
    CHECK(px[0] == 0u && px[1] == 0u);
    tools_move(&t, INT32_MAX, INT32_MIN);
    tools_move(&t, INT32_MIN, INT32_MAX);
    CHECK(px[0] == 0u && px[3] == 0u);
    CHECK(select_rect(&s, at(0, 0), at(0, 0), SELECT_REPLACE));
    tools_move(&t, 1, 0); /* only what is selected moves, and lands over what is there */
    CHECK(px[0] == 0u && px[1] == RED && px[2] == 0u);
    tools_move(&t, 2, 0);
    CHECK(px[0] == 0u && px[1] == GREEN && px[2] == RED);
    select_end(&s);
}

/* A 4 x 3 layer whose pixels are numbered, with an L of three pixels selected at (1, 0), (2, 0), (1, 1). */
static void numbered_with_an_l(uint32_t before[12], uint32_t px[12], struct selection *s) {
    for (uint32_t i = 0; i < 12u; i++) {
        before[i] = px[i] = 0xff000000u + i;
    }
    CHECK(select_begin(s, 4, 3) && select_rect(s, at(1, 0), at(2, 1), SELECT_REPLACE));
    CHECK(select_rect(s, at(2, 1), at(2, 1), SELECT_SUBTRACT));
}

static void test_cut_out(void) {
    uint32_t before[12], px[12];
    struct selection s;
    struct tools_target t = {px, before, 4, 3, &s};
    struct canvas_rect area;
    uint32_t *lifted;
    numbered_with_an_l(before, px, &s);
    lifted = tools_lifted(&t, &area);
    CHECK(lifted != NULL && area.x == 1 && area.y == 0 && area.w == 2 && area.h == 2);
    CHECK(lifted != NULL && lifted[0] == 0xff000001u && lifted[1] == 0xff000002u && lifted[2] == 0xff000005u && lifted[3] == 0u);
    tools_clear(&t);
    CHECK(px[1] == 0u && px[2] == 0u && px[5] == 0u && px[6] == 0xff000006u && px[0] == 0xff000000u);
    free(lifted);
    select_none(&s);
    lifted = tools_lifted(&t, &area); /* nothing selected: the whole layer */
    CHECK(lifted != NULL && area.w == 4 && area.h == 3 && lifted[11] == 0xff00000bu && lifted[1] == 0u);
    tools_clear(&t);
    CHECK(px[0] == 0u && px[11] == 0u);
    free(lifted);
    select_end(&s);
}

static void test_put_back(void) {
    static const uint32_t lifted[4] = {0xff000001u, 0xff000002u, 0xff000005u, 0u};
    uint32_t other[6] = {0};
    tools_put(other, 3, 2, lifted, (struct canvas_rect){1, 0, 2, 2}); /* where it was */
    CHECK(other[1] == 0xff000001u && other[2] == 0xff000002u && other[4] == 0xff000005u && other[0] == 0u);
    memset(other, 0, sizeof other);
    tools_put(other, 3, 2, lifted, (struct canvas_rect){-1, -1, 2, 2});
    CHECK(other[0] == 0u && other[1] == 0u); /* only its last pixel is in, and that one is see-through */
    tools_put(other, 3, 2, lifted, (struct canvas_rect){2, 1, 2, 2}); /* what does not fit is left out */
    CHECK(other[5] == 0xff000001u && other[4] == 0u);
    tools_put(other, 3, 2, lifted, (struct canvas_rect){50, 50, 2, 2});
    tools_put(other, 3, 2, lifted, (struct canvas_rect){INT32_MAX, INT32_MIN, 2, 2});
    CHECK(other[5] == 0xff000001u && other[0] == 0u);
}

int main(void) {
    RUN(test_the_tip);
    RUN(test_the_tip_outside);
    RUN(test_a_stroke);
    RUN(test_what_was_touched);
    RUN(test_ink_through_cover_and_selection);
    RUN(test_apply_keeps_to_its_part);
    RUN(test_the_bucket);
    RUN(test_between_two_colours);
    RUN(test_the_gradient);
    RUN(test_moving);
    RUN(test_cut_out);
    RUN(test_put_back);
    return check_failures != 0;
}
