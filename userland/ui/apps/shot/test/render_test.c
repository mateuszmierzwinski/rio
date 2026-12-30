/* render: the arrow's head, the contrast shade, a label's size, and what each kind of mark does to a picture's pixels. */
#include "render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

#define SIDE 64
#define WHITE 0xffffffffu
#define RED 0xffff0000u
#define YELLOW 0xffffff00u

static uint32_t px[SIDE * SIDE];
static struct canvas picture = {px, SIDE, SIDE, SIDE};
static struct marks *list;

static struct geom_point at(int32_t x, int32_t y) {
    return (struct geom_point){x, y};
}

static void white_picture(void) {
    for (uint32_t i = 0; i < SIDE * SIDE; i++) {
        px[i] = WHITE;
    }
    marks_init(list);
}

static uint32_t pixel(int32_t x, int32_t y) {
    return px[y * SIDE + x];
}

static bool line(enum mark_kind kind, canvas_color colour, int32_t size, struct geom_point a, struct geom_point b) {
    return marks_begin(list, kind, colour, size, a) && (marks_extend(list, b), marks_finish(list));
}

static bool near(float a, float b) {
    return fabsf(a - b) < 0.01f;
}

static void test_the_arrow_head(void) {
    float xy[6] = {0};
    CHECK(render_arrow_head(at(0, 10), at(40, 10), 3, xy)); /* pointing right: 12 long, 12 across */
    CHECK(near(xy[0], 40) && near(xy[1], 10) && near(xy[2], 28) && near(xy[3], 16) && near(xy[4], 28) && near(xy[5], 4));
    CHECK(render_arrow_head(at(10, 0), at(10, 100), 10, xy)); /* pointing down: 40 long */
    CHECK(near(xy[1], 100) && near(xy[3], 60) && near(xy[5], 60) && near(fabsf(xy[2] - xy[4]), 40));
    CHECK(render_arrow_head_length(1) == 12 && render_arrow_head_length(8) == 32 && render_arrow_head_length(-4) == 12);
}

static void test_no_head_without_a_direction(void) {
    float xy[6] = {7, 7, 7, 7, 7, 7};
    CHECK(!render_arrow_head(at(5, 5), at(5, 5), 3, xy) && xy[0] == 7 && xy[5] == 7);
}

static void test_the_contrast(void) {
    CHECK(render_contrast(WHITE) == 0xff000000u && render_contrast(YELLOW) == 0xff000000u);
    CHECK(render_contrast(0xff000000u) == WHITE && render_contrast(0xff0a84ffu) == WHITE && render_contrast(RED) == WHITE);
}

static void test_a_label_is_measured(void) {
    int32_t width = -1, height = -1;
    render_label_size(NULL, 20, "abcd", &width, &height);
    CHECK(width == 44 && height == 25);
    render_label_size(NULL, 20, "", &width, &height);
    CHECK(width == 0 && height == 25); /* no words: no width */
    render_label_size(NULL, -3, "a", &width, &height);
    CHECK(width == 1 && height == 1);
}

static void test_a_pen_and_a_box_colour_their_lines(void) {
    white_picture();
    CHECK(line(MARK_PEN, RED, 3, at(5, 5), at(30, 5)) && line(MARK_BOX, RED, 1, at(10, 20), at(40, 50)));
    render_marks(&picture, list, NULL);
    CHECK(pixel(15, 5) == RED && pixel(15, 4) == RED && pixel(15, 9) == WHITE);
    CHECK(pixel(10, 30) == RED && pixel(25, 50) == RED && pixel(25, 35) == WHITE); /* the box is not filled */
    marks_free(list);
}

static void test_an_erased_mark_is_not_drawn(void) {
    white_picture();
    CHECK(line(MARK_PEN, RED, 3, at(5, 5), at(30, 5)) && marks_erase(list, 0));
    render_marks(&picture, list, NULL);
    CHECK(pixel(15, 5) == WHITE);
    marks_free(list);
}

static void test_a_highlighter_leaves_what_is_under_it_readable(void) {
    white_picture();
    px[20 * SIDE + 20] = 0xff000000u; /* a black letter's pixel */
    CHECK(marks_begin(list, MARK_HIGHLIGHT, YELLOW, 14, at(10, 20)) && marks_extend(list, at(40, 20)));
    CHECK(marks_extend(list, at(10, 20)) && marks_finish(list)); /* there and back over itself */
    render_marks(&picture, list, NULL);
    CHECK((pixel(30, 20) & 0xffu) < 0xf0u && (pixel(30, 20) >> 16 & 0xffu) == 0xffu); /* yellowed, once */
    CHECK((pixel(30, 20) & 0xffu) > 0x60u);                                            /* and not laid on twice */
    CHECK((pixel(20, 20) >> 16 & 0xffu) < 0x80u);                                      /* the letter is still dark */
    CHECK(pixel(30, 40) == WHITE && pixel(30, 20) >> 24 == 0xffu);
    marks_free(list);
}

static void test_an_arrow_has_a_shaft_and_a_head(void) {
    white_picture();
    CHECK(line(MARK_ARROW, RED, 3, at(4, 32), at(60, 32)));
    render_marks(&picture, list, NULL);
    CHECK(pixel(20, 32) == RED && pixel(55, 32) == RED && pixel(50, 35) == RED && pixel(20, 38) == WHITE);
    marks_free(list);
}

static void test_marks_off_the_picture_draw_nothing(void) {
    white_picture();
    CHECK(line(MARK_PEN, RED, 12, at(-5000, -5000), at(-4000, -4990)) && line(MARK_HIGHLIGHT, RED, 36, at(9000, 9000), at(9100, 9100)));
    CHECK(line(MARK_ARROW, RED, 8, at(MARK_REACH, 5), at(MARK_REACH, 900)) && line(MARK_BOX, RED, 8, at(500, 500), at(900, 900)));
    render_marks(&picture, list, NULL);
    for (uint32_t i = 0; i < SIDE * SIDE; i++) {
        if (px[i] != WHITE) {
            CHECK(px[i] == WHITE);
            break;
        }
    }
    marks_free(list);
}

static void test_the_open_mark_and_its_caret(void) {
    white_picture();
    render_open(&picture, list, NULL); /* none open: nothing */
    CHECK(pixel(12, 12) == WHITE);
    CHECK(marks_begin(list, MARK_LABEL, RED, 24, at(10, 10)));
    render_open(&picture, list, NULL);
    CHECK(pixel(13, 20) == RED); /* the caret, where the words will begin */
    render_marks(&picture, list, NULL);
    marks_free(list);
}

/* The words in their colour inside a thin line of the opposite shade, with a real font. */
static void test_a_label_reads_on_any_ground(void) {
    static uint8_t ttf[1 << 20];
    FILE *f = fopen("third_party/fonts/go/Go-Regular.ttf", "rb");
    size_t n = f != NULL ? fread(ttf, 1, sizeof ttf, f) : 0;
    struct canvas_font font;
    uint32_t yellow = 0, black = 0;
    int32_t width = 0, height = 0;
    CHECK(f != NULL && fclose(f) == 0 && canvas_font_load(&font, ttf, n) == 0);
    white_picture();
    CHECK(marks_begin(list, MARK_LABEL, YELLOW, 32, at(4, 10)) && marks_type(list, "Hi") && marks_finish(list));
    render_marks(&picture, list, &font);
    for (uint32_t i = 0; i < SIDE * SIDE; i++) {
        yellow += (px[i] & 0xffu) < 0x40u && (px[i] >> 8 & 0xffu) > 0xc0u, black += (px[i] & 0x00ffffffu) < 0x00202020u;
    }
    CHECK(yellow > 20 && black > 20); /* yellow words on white would not read without the dark line */
    render_label_size(&font, 32, "Hi", &width, &height);
    CHECK(width > 15 && width < 50 && height == 40);
    canvas_font_free(&font);
    marks_free(list);
}

int main(void) {
    list = malloc(sizeof *list);
    if (list == NULL) {
        return 1;
    }
    RUN(test_the_arrow_head);
    RUN(test_no_head_without_a_direction);
    RUN(test_the_contrast);
    RUN(test_a_label_is_measured);
    RUN(test_a_pen_and_a_box_colour_their_lines);
    RUN(test_an_erased_mark_is_not_drawn);
    RUN(test_a_highlighter_leaves_what_is_under_it_readable);
    RUN(test_an_arrow_has_a_shaft_and_a_head);
    RUN(test_marks_off_the_picture_draw_nothing);
    RUN(test_the_open_mark_and_its_caret);
    RUN(test_a_label_reads_on_any_ground);
    free(list);
    return check_failures != 0;
}
