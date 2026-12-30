/* quokka: Quill is drawn, each face its own picture, inside the place asked. */
#include "quokka.h"

#include <string.h>

#include "check.h"

#define W 180
#define H 260
#define PAPER 0xfffff8eau
static uint32_t face[FACES][W * H];

static struct canvas canvas_of(int which) {
    return (struct canvas){face[which], W, H, W};
}

static void draw(int which, struct canvas_rect box) {
    struct canvas c = canvas_of(which);
    canvas_fill(&c, (struct canvas_rect){0, 0, W, H}, PAPER);
    quokka_draw(&c, box, (enum tutor_face)which);
}

static uint32_t drawn(int which) {
    uint32_t n = 0;
    for (int i = 0; i < W * H; i++) {
        n += face[which][i] != PAPER ? 1u : 0u;
    }
    return n;
}

static uint32_t differing(int a, int b) {
    uint32_t n = 0;
    for (int i = 0; i < W * H; i++) {
        n += face[a][i] != face[b][i] ? 1u : 0u;
    }
    return n;
}

static void test_every_face_is_a_picture_of_its_own(void) {
    for (int which = 0; which < FACES; which++) {
        draw(which, (struct canvas_rect){20, 20, 140, 220});
        CHECK(drawn(which) > 8000u);
    }
    CHECK(differing(FACE_EXPLAINING, FACE_CHEERING) > 500u && differing(FACE_EXPLAINING, FACE_PUZZLED) > 500u);
    CHECK(differing(FACE_CHEERING, FACE_PUZZLED) > 500u);
}

static void test_it_stays_in_its_box(void) {
    for (int which = 0; which < FACES; which++) {
        draw(which, (struct canvas_rect){20, 20, 140, 220});
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                bool inside = x >= 19 && x <= 161 && y >= 19 && y <= 241;
                CHECK(inside || face[which][y * W + x] == PAPER);
            }
        }
    }
}

static void test_the_same_face_is_the_same_picture(void) {
    static uint32_t again[W * H];
    draw(FACE_CHEERING, (struct canvas_rect){20, 20, 140, 220});
    memcpy(again, face[FACE_CHEERING], sizeof again);
    draw(FACE_CHEERING, (struct canvas_rect){20, 20, 140, 220});
    CHECK(memcmp(again, face[FACE_CHEERING], sizeof again) == 0);
}

static void test_no_place_or_a_place_off_the_canvas(void) {
    draw(FACE_EXPLAINING, (struct canvas_rect){20, 20, 0, 0});
    CHECK(drawn(FACE_EXPLAINING) == 0);
    draw(FACE_EXPLAINING, (struct canvas_rect){-5000, -5000, 300, 400});
    CHECK(drawn(FACE_EXPLAINING) == 0);
    draw(FACE_PUZZLED, (struct canvas_rect){100, 150, 400, 600}); /* mostly off the canvas: what is on it is drawn */
    CHECK(drawn(FACE_PUZZLED) > 0);
    draw(FACE_EXPLAINING, (struct canvas_rect){20, 20, 140, 220});
    quokka_draw(&(struct canvas){face[0], W, H, W}, (struct canvas_rect){20, 20, 140, 220}, (enum tutor_face)77); /* no such face: the usual one */
    CHECK(drawn(FACE_EXPLAINING) > 8000u);
}

int main(void) {
    RUN(test_every_face_is_a_picture_of_its_own);
    RUN(test_it_stays_in_its_box);
    RUN(test_the_same_face_is_the_same_picture);
    RUN(test_no_place_or_a_place_off_the_canvas);
    return check_failures != 0;
}
