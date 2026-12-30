/* draw: the pen's stamp, lines in every direction, rectangles, ellipses, the
 * flood and the colour picked, each inside the picture, across its edges and
 * far outside it. Every picture here has rows longer than its width, and the
 * pixels past each row's end are checked to be left alone. */
#include "draw.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

#define PAPER 0xffffffffu
#define INK 0xff102030u
#define OTHER 0xff00aa00u
#define GAP 3 /* pixels past a row's end that are not the picture's */
#define UNTOUCHED 0x5a5a5a5au

static struct canvas picture(int32_t width, int32_t height) {
    struct canvas c = {malloc((size_t)(width + GAP) * (size_t)height * sizeof(uint32_t)), width, height, width + GAP};
    for (int32_t i = 0; i < (width + GAP) * height; i++) {
        c.px[i] = i % (width + GAP) < width ? PAPER : UNTOUCHED;
    }
    return c;
}

static uint32_t at(const struct canvas *c, int32_t x, int32_t y) {
    return c->px[y * c->stride + x];
}

static int32_t count(const struct canvas *c, uint32_t color) {
    int32_t n = 0;
    for (int32_t y = 0; y < c->height; y++) {
        for (int32_t x = 0; x < c->width; x++) {
            n += at(c, x, y) == color;
        }
    }
    return n;
}

static bool gaps_are_untouched(const struct canvas *c) {
    for (int32_t y = 0; y < c->height; y++) {
        for (int32_t x = c->width; x < c->stride; x++) {
            if (at(c, x, y) != UNTOUCHED) {
                return false;
            }
        }
    }
    return true;
}

/* Whether part (x0, y0) .. of `big` is pixel for pixel the whole of `small`. */
static bool same_as_part(const struct canvas *small, const struct canvas *big, int32_t x0, int32_t y0) {
    for (int32_t y = 0; y < small->height; y++) {
        for (int32_t x = 0; x < small->width; x++) {
            if (at(small, x, y) != at(big, x + x0, y + y0)) {
                return false;
            }
        }
    }
    return true;
}

static struct draw_pen pen(int32_t size) {
    return (struct draw_pen){.size = size, .color = INK};
}

static struct draw_pen filling(int32_t size) {
    return (struct draw_pen){.size = size, .color = INK, .filled = true};
}

static void test_stamps(void) {
    struct canvas c = picture(40, 40);
    struct draw_pen one = pen(1), two = pen(2), four = pen(4), sixteen = pen(16), none = pen(0), less = pen(-9);
    draw_stamp(&c, (struct draw_point){5, 5}, &one);
    CHECK(count(&c, INK) == 1 && at(&c, 5, 5) == INK);
    draw_stamp(&c, (struct draw_point){10, 5}, &two);
    CHECK(count(&c, INK) == 5 && at(&c, 9, 4) == INK && at(&c, 10, 5) == INK);
    draw_stamp(&c, (struct draw_point){20, 5}, &four); /* a square of 16 without its corners */
    CHECK(count(&c, INK) == 17 && at(&c, 18, 3) == PAPER && at(&c, 21, 6) == PAPER && at(&c, 19, 3) == INK && at(&c, 18, 4) == INK);
    draw_stamp(&c, (struct draw_point){20, 25}, &sixteen); /* 12..27 by 17..32: round, as wide as it says */
    CHECK(at(&c, 12, 17) == PAPER && at(&c, 27, 32) == PAPER && at(&c, 12, 25) == INK && at(&c, 27, 25) == INK);
    CHECK(at(&c, 20, 17) == INK && at(&c, 20, 32) == INK && at(&c, 11, 25) == PAPER && at(&c, 28, 25) == PAPER);
    draw_stamp(&c, (struct draw_point){35, 35}, &none); /* a size that is none is one pixel */
    draw_stamp(&c, (struct draw_point){37, 37}, &less);
    CHECK(at(&c, 35, 35) == INK && at(&c, 34, 35) == PAPER && at(&c, 37, 37) == INK && at(&c, 36, 37) == PAPER);
    CHECK(gaps_are_untouched(&c));
    free(c.px);
}

static void test_stamps_at_the_edges(void) {
    struct canvas c = picture(10, 10);
    struct draw_pen eight = pen(8), huge = pen(100000);
    draw_stamp(&c, (struct draw_point){0, 0}, &eight); /* a quarter of it is in the picture */
    CHECK(at(&c, 0, 0) == INK && at(&c, 3, 0) == INK && at(&c, 0, 3) == INK && at(&c, 4, 0) == PAPER && at(&c, 0, 4) == PAPER);
    draw_stamp(&c, (struct draw_point){9, 9}, &eight);
    CHECK(at(&c, 9, 9) == INK && at(&c, 5, 9) == INK && at(&c, 4, 9) == PAPER && gaps_are_untouched(&c));
    free(c.px);
    c = picture(10, 10);
    draw_stamp(&c, (struct draw_point){-100, 5}, &eight); /* nowhere near */
    draw_stamp(&c, (struct draw_point){5, 1000000}, &eight);
    draw_stamp(&c, (struct draw_point){INT32_MIN, INT32_MIN}, &eight);
    draw_stamp(&c, (struct draw_point){INT32_MAX, INT32_MAX}, &eight);
    CHECK(count(&c, INK) == 0);
    draw_stamp(&c, (struct draw_point){-40, 5}, &huge); /* wider than a pen is: taken as DRAW_SIZE_MAX, which does not reach */
    CHECK(count(&c, INK) == 0);
    draw_stamp(&c, (struct draw_point){-30, 5}, &huge); /* and from here it does: 64 across, to column 1 */
    CHECK(at(&c, 0, 5) == INK && at(&c, 1, 5) == INK && at(&c, 2, 5) == PAPER && gaps_are_untouched(&c));
    free(c.px);
}

/* A thin line has one pixel a step of its longer axis, both ends among them, whichever way it is drawn. */
static void test_lines_in_every_octant(void) {
    static const struct draw_point ways[] = {{7, 3}, {3, 7}, {-3, 7}, {-7, 3}, {-7, -3}, {-3, -7}, {3, -7}, {7, -3},
                                             {7, 0}, {0, 7}, {-7, 0}, {0, -7}, {7, 7}, {-7, 7}, {-7, -7}, {7, -7}};
    struct draw_pen thin = pen(1);
    for (uint32_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
        struct canvas c = picture(21, 21), back = picture(21, 21);
        struct draw_point from = {10, 10}, to = {10 + ways[i].x, 10 + ways[i].y};
        draw_line(&c, from, to, &thin);
        draw_line(&back, to, from, &thin);
        CHECK(count(&c, INK) == 8 && at(&c, from.x, from.y) == INK && at(&c, to.x, to.y) == INK);
        CHECK(count(&back, INK) == 8 && at(&back, from.x, from.y) == INK && at(&back, to.x, to.y) == INK);
        CHECK(gaps_are_untouched(&c));
        free(c.px), free(back.px);
    }
}

static void test_lines_that_are_special(void) {
    struct canvas c = picture(20, 20);
    struct draw_pen thin = pen(1), four = pen(4);
    draw_line(&c, (struct draw_point){4, 4}, (struct draw_point){4, 4}, &thin); /* a single point */
    CHECK(count(&c, INK) == 1 && at(&c, 4, 4) == INK);
    draw_line(&c, (struct draw_point){0, 9}, (struct draw_point){19, 9}, &thin); /* level: its row and no other */
    CHECK(count(&c, INK) == 21 && at(&c, 0, 9) == INK && at(&c, 19, 9) == INK);
    draw_line(&c, (struct draw_point){0, 0}, (struct draw_point){19, 19}, &thin); /* a diagonal steps both ways at once */
    for (int32_t i = 0; i < 20; i++) {
        CHECK(at(&c, i, i) == INK);
    }
    free(c.px);
    c = picture(20, 20);
    draw_line(&c, (struct draw_point){5, 10}, (struct draw_point){14, 10}, &four); /* a wide one: four rows, round ends */
    CHECK(at(&c, 5, 8) == INK && at(&c, 14, 11) == INK && at(&c, 9, 7) == PAPER && at(&c, 9, 12) == PAPER);
    CHECK(at(&c, 3, 10) == INK && at(&c, 2, 10) == PAPER && at(&c, 15, 10) == INK && at(&c, 16, 10) == PAPER);
    CHECK(gaps_are_untouched(&c));
    free(c.px);
}

/* A line that leaves the picture draws the same pixels inside it as the same line on a picture that holds all of it. */
static void test_lines_across_the_edges(void) {
    struct canvas small = picture(20, 20), big = picture(60, 60);
    struct draw_pen thin = pen(1), eight = pen(8);
    draw_line(&small, (struct draw_point){-5, -3}, (struct draw_point){25, 17}, &thin);
    draw_line(&big, (struct draw_point){15, 17}, (struct draw_point){45, 37}, &thin);
    draw_line(&small, (struct draw_point){30, -11}, (struct draw_point){-9, 33}, &eight);
    draw_line(&big, (struct draw_point){50, 9}, (struct draw_point){11, 53}, &eight);
    CHECK(count(&small, INK) > 20 && same_as_part(&small, &big, 20, 20) && gaps_are_untouched(&small));
    free(small.px), free(big.px);
}

static void test_lines_from_far_away(void) {
    struct canvas c = picture(16, 16);
    struct draw_pen thin = pen(1);
    draw_line(&c, (struct draw_point){-1000000, 5}, (struct draw_point){1000000, 5}, &thin);
    CHECK(count(&c, INK) == 16 && at(&c, 0, 5) == INK && at(&c, 15, 5) == INK);
    draw_line(&c, (struct draw_point){7, INT32_MIN}, (struct draw_point){7, INT32_MAX}, &thin); /* as long as a line can be */
    CHECK(count(&c, INK) == 31 && at(&c, 7, 0) == INK && at(&c, 7, 15) == INK);
    free(c.px);
    c = picture(16, 16);
    draw_line(&c, (struct draw_point){INT32_MIN, INT32_MIN}, (struct draw_point){INT32_MAX, INT32_MAX}, &thin);
    CHECK(count(&c, INK) == 16 && at(&c, 0, 0) == INK && at(&c, 9, 9) == INK && at(&c, 15, 15) == INK);
    draw_line(&c, (struct draw_point){INT32_MAX, INT32_MIN}, (struct draw_point){INT32_MIN, INT32_MAX}, &thin); /* the other diagonal of everything passes at x + y = -1: just outside */
    CHECK(count(&c, INK) == 16);
    draw_line(&c, (struct draw_point){-500, -20}, (struct draw_point){900, -20}, &thin); /* wholly outside, above */
    draw_line(&c, (struct draw_point){100, 0}, (struct draw_point){200, 15}, &thin);     /* and to the right */
    draw_line(&c, (struct draw_point){INT32_MIN, 3}, (struct draw_point){INT32_MIN + 5, 9}, &thin);
    CHECK(count(&c, INK) == 16 && gaps_are_untouched(&c));
    free(c.px);
}

static void test_rectangles(void) {
    struct canvas c = picture(20, 20), turned = picture(20, 20);
    struct draw_pen thin = pen(1), full = filling(1);
    draw_rect(&c, (struct draw_point){3, 4}, (struct draw_point){7, 7}, &thin); /* 5 by 4: its outline is 14 pixels */
    CHECK(count(&c, INK) == 14 && at(&c, 3, 4) == INK && at(&c, 7, 7) == INK && at(&c, 4, 5) == PAPER && at(&c, 6, 6) == PAPER);
    CHECK(at(&c, 2, 4) == PAPER && at(&c, 8, 7) == PAPER && at(&c, 3, 3) == PAPER && at(&c, 7, 8) == PAPER);
    draw_rect(&turned, (struct draw_point){7, 4}, (struct draw_point){3, 7}, &thin); /* the corners in another order */
    CHECK(same_as_part(&c, &turned, 0, 0));
    draw_rect(&c, (struct draw_point){7, 7}, (struct draw_point){3, 4}, &full);
    CHECK(count(&c, INK) == 20 && at(&c, 5, 5) == INK);
    draw_rect(&c, (struct draw_point){12, 12}, (struct draw_point){12, 12}, &thin); /* no size: one pixel */
    CHECK(count(&c, INK) == 21 && at(&c, 12, 12) == INK);
    draw_rect(&c, (struct draw_point){12, 15}, (struct draw_point){16, 15}, &full); /* one row: a line */
    draw_rect(&c, (struct draw_point){18, 10}, (struct draw_point){18, 13}, &thin); /* one column */
    CHECK(count(&c, INK) == 30 && at(&c, 16, 15) == INK && at(&c, 18, 13) == INK && gaps_are_untouched(&c));
    free(c.px), free(turned.px);
}

static void test_rectangles_across_the_edges(void) {
    struct canvas c = picture(10, 10);
    struct draw_pen thin = pen(1), full = filling(1), wide = pen(4);
    draw_rect(&c, (struct draw_point){-5, -5}, (struct draw_point){4, 4}, &thin); /* its right and bottom sides only */
    CHECK(count(&c, INK) == 9 && at(&c, 4, 0) == INK && at(&c, 0, 4) == INK && at(&c, 4, 4) == INK && at(&c, 0, 0) == PAPER);
    draw_rect(&c, (struct draw_point){-50, -50}, (struct draw_point){-10, -10}, &full); /* outside */
    draw_rect(&c, (struct draw_point){20, 3}, (struct draw_point){90, 6}, &full);
    draw_rect(&c, (struct draw_point){-1000, -1000}, (struct draw_point){1000, 1000}, &wide); /* around: its sides are far off */
    CHECK(count(&c, INK) == 9);
    draw_rect(&c, (struct draw_point){INT32_MIN, INT32_MIN}, (struct draw_point){INT32_MAX, INT32_MAX}, &full); /* over all of it */
    CHECK(count(&c, INK) == 100 && gaps_are_untouched(&c));
    free(c.px);
    c = picture(10, 10);
    draw_rect(&c, (struct draw_point){2, 2}, (struct draw_point){7, 7}, &wide); /* a wide pen's sides lie on both sides of the box */
    CHECK(at(&c, 0, 4) == INK && at(&c, 3, 4) == INK && at(&c, 4, 4) == PAPER && at(&c, 4, 3) == INK && at(&c, 8, 4) == INK);
    free(c.px);
}

/* The ellipse of a box as two pictures: its outline alone, and filled. */
static void both_ellipses(struct canvas *edge, struct canvas *full, struct draw_point a, struct draw_point b) {
    struct draw_pen thin = pen(1), filled = filling(1);
    draw_ellipse(edge, a, b, &thin);
    draw_ellipse(full, a, b, &filled);
}

/* Whether a pixel of the outline has a neighbour, beside or above or below, that the filled ellipse does not hold. */
static bool is_on_the_rim(const struct canvas *full, int32_t x, int32_t y) {
    return x == 0 || y == 0 || x == full->width - 1 || y == full->height - 1 || at(full, x - 1, y) != INK ||
           at(full, x + 1, y) != INK || at(full, x, y - 1) != INK || at(full, x, y + 1) != INK;
}

/* The outline is the filled ellipse's rim and nothing else, and both are the same left to right and top to bottom. */
static void check_an_ellipse(int32_t wide, int32_t tall) {
    struct canvas edge = picture(wide + 4, tall + 4), full = picture(wide + 4, tall + 4);
    both_ellipses(&edge, &full, (struct draw_point){2, 2}, (struct draw_point){wide + 1, tall + 1});
    for (int32_t y = 0; y < edge.height; y++) {
        for (int32_t x = 0; x < edge.width; x++) {
            bool in_box = x >= 2 && y >= 2 && x <= wide + 1 && y <= tall + 1;
            CHECK(at(&edge, x, y) == at(&edge, edge.width - 1 - x, y) && at(&edge, x, y) == at(&edge, x, edge.height - 1 - y));
            CHECK(at(&full, x, y) == at(&full, full.width - 1 - x, y) && at(&full, x, y) == at(&full, x, full.height - 1 - y));
            CHECK(in_box || at(&full, x, y) == PAPER);
            CHECK((at(&edge, x, y) == INK) == (at(&full, x, y) == INK && is_on_the_rim(&full, x, y)));
        }
    }
    CHECK(at(&full, 2 + wide / 2, 2) == INK && at(&full, 2 + wide / 2, tall + 1) == INK); /* it touches its box on all four sides */
    CHECK(at(&full, 2, 2 + tall / 2) == INK && at(&full, wide + 1, 2 + tall / 2) == INK);
    CHECK(gaps_are_untouched(&edge) && gaps_are_untouched(&full));
    free(edge.px), free(full.px);
}

static void test_ellipses(void) {
    struct canvas edge = picture(13, 13), full = picture(13, 13);
    static const int32_t sizes[][2] = {{9, 9}, {8, 6}, {30, 11}, {11, 30}, {2, 40}, {40, 3}, {3, 3}, {4, 4}, {64, 64}, {1, 9}, {9, 1}};
    both_ellipses(&edge, &full, (struct draw_point){2, 2}, (struct draw_point){10, 10}); /* a circle 9 across */
    CHECK(at(&edge, 6, 2) == INK && at(&edge, 2, 6) == INK && at(&edge, 6, 6) == PAPER && at(&edge, 2, 2) == PAPER);
    CHECK(at(&full, 6, 6) == INK && at(&full, 2, 2) == PAPER && at(&full, 10, 10) == PAPER);
    CHECK(count(&full, INK) > 55 && count(&full, INK) < 75 && count(&edge, INK) >= 20 && count(&edge, INK) <= 32); /* about 64, and about 28 around */
    free(edge.px), free(full.px);
    for (uint32_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        check_an_ellipse(sizes[i][0], sizes[i][1]);
    }
}

static void test_ellipses_of_no_size(void) {
    struct canvas c = picture(12, 12);
    struct draw_pen thin = pen(1), full = filling(1);
    draw_ellipse(&c, (struct draw_point){1, 1}, (struct draw_point){1, 1}, &thin); /* one pixel */
    CHECK(count(&c, INK) == 1 && at(&c, 1, 1) == INK);
    draw_ellipse(&c, (struct draw_point){3, 5}, (struct draw_point){3, 1}, &full); /* one column, its corners given bottom first */
    CHECK(count(&c, INK) == 6 && at(&c, 3, 1) == INK && at(&c, 3, 5) == INK);
    draw_ellipse(&c, (struct draw_point){5, 8}, (struct draw_point){9, 8}, &thin); /* one row */
    CHECK(count(&c, INK) == 11 && at(&c, 5, 8) == INK && at(&c, 9, 8) == INK);
    draw_ellipse(&c, (struct draw_point){6, 2}, (struct draw_point){7, 3}, &thin); /* two by two: all four */
    CHECK(count(&c, INK) == 15 && at(&c, 6, 2) == INK && at(&c, 7, 3) == INK && gaps_are_untouched(&c));
    free(c.px);
}

static void test_ellipses_across_the_edges(void) {
    struct canvas small = picture(20, 20), big = picture(60, 60), c = picture(10, 10);
    struct draw_pen thin = pen(1), full = filling(1), wide = filling(6);
    draw_ellipse(&small, (struct draw_point){-8, -6}, (struct draw_point){12, 25}, &wide); /* the same inside as on a picture that holds it all */
    draw_ellipse(&big, (struct draw_point){12, 14}, (struct draw_point){32, 45}, &wide);
    draw_ellipse(&small, (struct draw_point){9, 13}, (struct draw_point){31, 29}, &thin);
    draw_ellipse(&big, (struct draw_point){29, 33}, (struct draw_point){51, 49}, &thin);
    CHECK(count(&small, INK) > 100 && same_as_part(&small, &big, 20, 20) && gaps_are_untouched(&small));
    draw_ellipse(&c, (struct draw_point){-90, -90}, (struct draw_point){-20, -20}, &wide); /* outside */
    draw_ellipse(&c, (struct draw_point){40, 2}, (struct draw_point){70, 8}, &full);
    draw_ellipse(&c, (struct draw_point){INT32_MIN, INT32_MIN}, (struct draw_point){INT32_MAX, INT32_MAX}, &thin); /* its outline is nowhere near */
    CHECK(count(&c, INK) == 0);
    draw_ellipse(&c, (struct draw_point){INT32_MIN, INT32_MIN}, (struct draw_point){INT32_MAX, INT32_MAX}, &full); /* its inside is everywhere */
    CHECK(count(&c, INK) == 100 && gaps_are_untouched(&c));
    free(small.px), free(big.px), free(c.px);
}

static void test_floods(void) {
    struct canvas c = picture(20, 20);
    struct draw_pen thin = pen(1);
    draw_rect(&c, (struct draw_point){5, 5}, (struct draw_point){14, 14}, &thin);
    CHECK(draw_flood(&c, (struct draw_point){9, 9}, OTHER) == 64); /* the 8 by 8 inside, and not through the outline */
    CHECK(count(&c, OTHER) == 64 && at(&c, 6, 6) == OTHER && at(&c, 13, 13) == OTHER && at(&c, 4, 4) == PAPER && at(&c, 5, 5) == INK);
    CHECK(draw_flood(&c, (struct draw_point){9, 9}, OTHER) == 0); /* the colour it has: nothing to do */
    CHECK(draw_flood(&c, (struct draw_point){0, 0}, OTHER) == 400 - 100); /* around the box, as far as the picture's edges */
    CHECK(count(&c, PAPER) == 0 && count(&c, INK) == 36 && gaps_are_untouched(&c));
    CHECK(draw_flood(&c, (struct draw_point){5, 5}, PAPER) == 36); /* the outline itself is one piece */
    CHECK(draw_flood(&c, (struct draw_point){-1, 3}, INK) == 0 && draw_flood(&c, (struct draw_point){3, 20}, INK) == 0); /* outside */
    CHECK(draw_flood(&c, (struct draw_point){INT32_MAX, INT32_MIN}, INK) == 0 && count(&c, INK) == 0);
    free(c.px);
}

/* What a recursive flood would fall over: one winding corridor through every other row of a large picture, and squares that only touch at their corners. */
static void test_floods_that_are_hard(void) {
    struct canvas c = picture(400, 401), squares = picture(8, 8), one = picture(1, 1);
    struct draw_pen thin = pen(1);
    for (int32_t y = 1; y < 401; y += 2) { /* walls with a gap at alternate ends */
        draw_line(&c, (struct draw_point){(y / 2) % 2 == 0 ? 0 : 1, y}, (struct draw_point){(y / 2) % 2 == 0 ? 398 : 399, y}, &thin);
    }
    CHECK(draw_flood(&c, (struct draw_point){0, 0}, OTHER) == 400 * 401 - 200 * 399);
    CHECK(count(&c, PAPER) == 0 && at(&c, 399, 400) == OTHER && gaps_are_untouched(&c));
    for (int32_t i = 0; i < 64; i++) {
        squares.px[(i / 8) * squares.stride + i % 8] = (i / 8 + i % 8) % 2 == 0 ? INK : PAPER;
    }
    CHECK(draw_flood(&squares, (struct draw_point){0, 0}, OTHER) == 1 && count(&squares, OTHER) == 1); /* a corner is no way through */
    CHECK(draw_flood(&one, (struct draw_point){0, 0}, INK) == 1 && one.px[0] == INK && gaps_are_untouched(&one));
    free(c.px), free(squares.px), free(one.px);
}

static void test_the_colour_picked(void) {
    struct canvas c = picture(6, 4);
    canvas_color got = 7;
    c.px[2 * c.stride + 5] = OTHER;
    CHECK(draw_pick(&c, (struct draw_point){5, 2}, &got) && got == OTHER);
    CHECK(draw_pick(&c, (struct draw_point){0, 0}, &got) && got == PAPER);
    got = 7;
    CHECK(!draw_pick(&c, (struct draw_point){6, 2}, &got) && !draw_pick(&c, (struct draw_point){5, 4}, &got)); /* the gap past a row is not the picture */
    CHECK(!draw_pick(&c, (struct draw_point){-1, 0}, &got) && !draw_pick(&c, (struct draw_point){0, INT32_MIN}, &got) && got == 7);
    free(c.px);
}

static bool is_rect(struct canvas_rect r, int32_t x, int32_t y, int32_t w, int32_t h) {
    return r.x == x && r.y == y && r.w == w && r.h == h;
}

static void test_what_to_show_again(void) {
    struct canvas c = picture(100, 80);
    struct canvas_rect none = {0, 0, 0, 0}, a = {10, 10, 5, 5}, b = {30, 2, 4, 40};
    CHECK(is_rect(draw_bounds(&c, (struct draw_point){20, 30}, (struct draw_point){40, 10}, 4), 16, 6, 29, 29));
    CHECK(is_rect(draw_bounds(&c, (struct draw_point){50, 50}, (struct draw_point){50, 50}, 1), 49, 49, 3, 3));
    CHECK(is_rect(draw_bounds(&c, (struct draw_point){-30, -30}, (struct draw_point){5, 200}, 2), 0, 0, 8, 80)); /* cut to the picture */
    CHECK(is_rect(draw_bounds(&c, (struct draw_point){INT32_MIN, INT32_MIN}, (struct draw_point){INT32_MAX, INT32_MAX}, 64), 0, 0, 100, 80));
    CHECK(draw_bounds(&c, (struct draw_point){-30, 5}, (struct draw_point){-20, 9}, 4).w == 0); /* none of it is in the picture */
    CHECK(draw_bounds(&c, (struct draw_point){5, 300}, (struct draw_point){9, 400}, 4).w == 0);
    CHECK(is_rect(draw_union(a, b), 10, 2, 24, 40) && is_rect(draw_union(b, a), 10, 2, 24, 40));
    CHECK(is_rect(draw_union(none, a), 10, 10, 5, 5) && is_rect(draw_union(a, none), 10, 10, 5, 5) && draw_union(none, none).w == 0);
    free(c.px);
}

int main(void) {
    RUN(test_stamps);
    RUN(test_stamps_at_the_edges);
    RUN(test_lines_in_every_octant);
    RUN(test_lines_that_are_special);
    RUN(test_lines_across_the_edges);
    RUN(test_lines_from_far_away);
    RUN(test_rectangles);
    RUN(test_rectangles_across_the_edges);
    RUN(test_ellipses);
    RUN(test_ellipses_of_no_size);
    RUN(test_ellipses_across_the_edges);
    RUN(test_floods);
    RUN(test_floods_that_are_hard);
    RUN(test_the_colour_picked);
    RUN(test_what_to_show_again);
    return check_failures != 0;
}
