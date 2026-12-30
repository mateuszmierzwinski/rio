/* transform: turns, mirrors, scales and resizes of small pictures against
 * the pixels worked out by hand; to one pixel and from one pixel; and a
 * document changed whole or not at all. */
#include "transform.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

/* A 3 x 2 picture:  1 2 3
 *                   4 5 6 */
static const uint32_t six[6] = {1, 2, 3, 4, 5, 6};

static bool is(const uint32_t *px, const uint32_t *wanted, size_t n) {
    return px != NULL && memcmp(px, wanted, n * sizeof *px) == 0;
}

static uint32_t *turned(const uint32_t *px, int32_t w, int32_t h, enum transform_turn way) {
    struct transform t = {.kind = TRANSFORM_TURN, .turn = way};
    return transform_made(px, w, h, &t);
}

static uint32_t *scaled(const uint32_t *px, int32_t w, int32_t h, int32_t to_w, int32_t to_h, bool smooth) {
    struct transform t = {.kind = TRANSFORM_SCALE, .width = to_w, .height = to_h, .smooth = smooth};
    return transform_made(px, w, h, &t);
}

static uint32_t *resized(const uint32_t *px, int32_t w, int32_t h, struct canvas_rect to) {
    struct transform t = {.kind = TRANSFORM_RESIZE, .width = to.w, .height = to.h, .x = to.x, .y = to.y};
    return transform_made(px, w, h, &t);
}

static void test_turns(void) {
    static const uint32_t right[6] = {4, 1, 5, 2, 6, 3}, left[6] = {3, 6, 2, 5, 1, 4}, half[6] = {6, 5, 4, 3, 2, 1};
    uint32_t *r = turned(six, 3, 2, TURN_RIGHT), *l = turned(six, 3, 2, TURN_LEFT), *h = turned(six, 3, 2, TURN_HALF);
    uint32_t *back = r != NULL ? turned(r, 2, 3, TURN_LEFT) : NULL, *round = r != NULL ? turned(r, 2, 3, TURN_RIGHT) : NULL;
    struct transform t = {.kind = TRANSFORM_TURN, .turn = TURN_RIGHT};
    int32_t w = 3, hh = 2;
    CHECK(is(r, right, 6) && is(l, left, 6) && is(h, half, 6));
    CHECK(is(back, six, 6));   /* right, then left: as it was */
    CHECK(is(round, half, 6)); /* right twice is a half turn */
    transform_size(&t, &w, &hh);
    CHECK(w == 2 && hh == 3);
    t.turn = TURN_HALF;
    transform_size(&t, &w, &hh);
    CHECK(w == 2 && hh == 3);
    free(r), free(l), free(h), free(back), free(round);
}

static void test_mirrors(void) {
    static const uint32_t sideways[6] = {3, 2, 1, 6, 5, 4}, upside_down[6] = {4, 5, 6, 1, 2, 3};
    uint32_t px[6], nine[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9}, one[1] = {7};
    memcpy(px, six, sizeof px);
    transform_flip(px, 3, 2, false);
    CHECK(is(px, sideways, 6));
    transform_flip(px, 3, 2, false);
    CHECK(is(px, six, 6));
    transform_flip(px, 3, 2, true);
    CHECK(is(px, upside_down, 6));
    transform_flip(nine, 3, 3, true); /* an odd height: the middle row stays */
    CHECK(nine[3] == 4 && nine[4] == 5 && nine[0] == 7 && nine[8] == 3);
    transform_flip(one, 1, 1, false), transform_flip(one, 1, 1, true);
    CHECK(one[0] == 7);
}

static void test_scale_to_the_nearest(void) {
    static const uint32_t four[4] = {1, 2, 3, 4};
    static const uint32_t doubled[16] = {1, 1, 2, 2, 1, 1, 2, 2, 3, 3, 4, 4, 3, 3, 4, 4};
    static const uint32_t nine[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    uint32_t *up = scaled(four, 2, 2, 4, 4, false), *same = scaled(six, 3, 2, 3, 2, false);
    uint32_t *down = up != NULL ? scaled(up, 4, 4, 2, 2, false) : NULL;
    uint32_t *one = scaled(nine, 3, 3, 1, 1, false), *from_one = scaled(four + 2, 1, 1, 3, 2, false);
    static const uint32_t threes[6] = {3, 3, 3, 3, 3, 3};
    CHECK(is(up, doubled, 16) && is(same, six, 6) && is(down, four, 4));
    CHECK(one != NULL && one[0] == 5); /* to one pixel: the middle one */
    CHECK(is(from_one, threes, 6));    /* from one pixel: all of them it */
    free(up), free(same), free(down), free(one), free(from_one);
}

static void test_scale_smoothly(void) {
    static const uint32_t greys[4] = {0xff000000u, 0xff646464u, 0xff646464u, 0xffc8c8c8u};
    static const uint32_t edge[2] = {0xffff0000u, 0x0000ff00u}; /* opaque red beside see-through green */
    static const uint32_t one = 0x80123456u;
    uint32_t *middle = scaled(greys, 2, 2, 1, 1, true), *same = scaled(greys, 2, 2, 2, 2, true);
    uint32_t *mixed = scaled(edge, 2, 1, 1, 1, true), *from_one = scaled(&one, 1, 1, 4, 4, true);
    uint32_t *wide = scaled(greys, 2, 2, 4, 2, true);
    CHECK(middle != NULL && middle[0] == 0xff646464u); /* (0 + 100 + 100 + 200) / 4 */
    CHECK(is(same, greys, 4));                         /* the same size: exactly the same */
    CHECK(mixed != NULL && mixed[0] == 0x80ff0000u);   /* half seen, and none of the hidden green in it */
    for (int i = 0; from_one != NULL && i < 16; i++) {
        CHECK(from_one[i] == one);
    }
    /* Twice as wide: the ends are the old ends, the two between a quarter and three quarters of the way. */
    CHECK(wide != NULL && wide[0] == 0xff000000u && wide[1] == 0xff191919u && wide[2] == 0xff4b4b4bu && wide[3] == 0xff646464u);
    free(middle), free(same), free(mixed), free(from_one), free(wide);
}

static void test_resize(void) {
    static const uint32_t four[4] = {1, 2, 3, 4};
    static const uint32_t placed[12] = {0, 0, 0, 0, 0, 1, 2, 0, 0, 3, 4, 0};
    static const uint32_t nine[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    uint32_t *larger = resized(four, 2, 2, (struct canvas_rect){1, 1, 4, 3});
    uint32_t *cropped = resized(nine, 3, 3, (struct canvas_rect){-1, -1, 1, 1});
    uint32_t *corner = resized(nine, 3, 3, (struct canvas_rect){-2, -1, 2, 2});
    uint32_t *away = resized(nine, 3, 3, (struct canvas_rect){INT32_MAX, INT32_MIN, 2, 2});
    CHECK(is(larger, placed, 12));
    CHECK(cropped != NULL && cropped[0] == 5);
    CHECK(corner != NULL && corner[0] == 6 && corner[1] == 0 && corner[2] == 9 && corner[3] == 0);
    CHECK(away != NULL && away[0] == 0 && away[3] == 0); /* wholly outside: see-through */
    free(larger), free(cropped), free(corner), free(away);
}

static void test_sizes_that_are_none(void) {
    CHECK(scaled(six, 3, 2, 0, 5, false) == NULL && scaled(six, 3, 2, 5, -1, true) == NULL);
    CHECK(scaled(six, 0, 2, 4, 4, false) == NULL && resized(six, 3, 2, (struct canvas_rect){0, 0, 0, 0}) == NULL);
    CHECK(turned(six, 3, 0, TURN_RIGHT) == NULL);
}

/* A 3 x 2 document of two layers, the upper one the lower one's pixels plus 10. */
static struct document two_layers(void) {
    struct document d;
    CHECK(doc_begin(&d, 3, 2) && doc_add(&d, "lower") && doc_add(&d, "upper"));
    for (uint32_t i = 0; i < 6u; i++) {
        d.layer[0].px[i] = six[i], d.layer[1].px[i] = six[i] + 10u;
    }
    return d;
}

static void test_a_document_changes_whole(void) {
    static const uint32_t right[6] = {4, 1, 5, 2, 6, 3}, sideways[6] = {13, 12, 11, 16, 15, 14};
    struct document d = two_layers();
    struct transform turn = {.kind = TRANSFORM_TURN, .turn = TURN_RIGHT};
    struct transform crop = {.kind = TRANSFORM_RESIZE, .width = 1, .height = 1, .x = -1, .y = -1};
    CHECK(transform_document(&d, &turn) && d.width == 2 && d.height == 3 && d.count == 2 && d.active == 1);
    CHECK(is(d.layer[0].px, right, 6) && d.layer[1].px[0] == 14 && strcmp(d.layer[1].name, "upper") == 0);
    turn.turn = TURN_LEFT;
    CHECK(transform_document(&d, &turn) && d.width == 3 && d.height == 2 && is(d.layer[0].px, six, 6));
    transform_flip_document(&d, false);
    CHECK(is(d.layer[1].px, sideways, 6) && d.layer[0].px[0] == 3);
    transform_flip_document(&d, false);
    CHECK(transform_document(&d, &crop) && d.width == 1 && d.height == 1 && d.layer[0].px[0] == 5 && d.layer[1].px[0] == 15);
    doc_end(&d);
}

static void test_a_document_is_left_alone_when_it_cannot_change(void) {
    struct document d = two_layers();
    const uint32_t *lower = d.layer[0].px, *upper = d.layer[1].px;
    struct transform too_wide = {.kind = TRANSFORM_SCALE, .width = DOC_SIDE_MAX + 1, .height = 2};
    struct transform too_many = {.kind = TRANSFORM_SCALE, .width = DOC_SIDE_MAX, .height = DOC_SIDE_MAX};
    struct transform none = {.kind = TRANSFORM_RESIZE, .width = 0, .height = 4};
    struct transform negative = {.kind = TRANSFORM_SCALE, .width = -3, .height = -2, .smooth = true};
    CHECK(!transform_document(&d, &too_wide) && !transform_document(&d, &too_many));
    CHECK(!transform_document(&d, &none) && !transform_document(&d, &negative));
    CHECK(d.width == 3 && d.height == 2 && d.layer[0].px == lower && d.layer[1].px == upper && is(d.layer[0].px, six, 6));
    doc_end(&d);
}

int main(void) {
    RUN(test_turns);
    RUN(test_mirrors);
    RUN(test_scale_to_the_nearest);
    RUN(test_scale_smoothly);
    RUN(test_resize);
    RUN(test_sizes_that_are_none);
    RUN(test_a_document_changes_whole);
    RUN(test_a_document_is_left_alone_when_it_cannot_change);
    return check_failures != 0;
}
