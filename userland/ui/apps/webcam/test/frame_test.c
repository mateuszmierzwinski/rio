/* frame: YUYV into pixels, a picture fitted into a space, the sizes offered, a photograph's name. */
#include "frame.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                  \
        }                                                                \
    } while (0)

static void test_yuy2(void) {
    /* Two pixels a row, two rows: white and black, then red-ish and the same chroma darker. */
    static const uint8_t yuy2[8] = {235, 128, 16, 128, 81, 90, 41, 240};
    uint32_t px[4] = {1, 2, 3, 4};
    CHECK(frame_from_yuy2(yuy2, sizeof yuy2, 2, 2, px));
    CHECK(px[0] == 0xffffffffu && px[1] == 0xff000000u);
    CHECK((px[2] >> 16 & 0xffu) > 240u && (px[2] >> 8 & 0xffu) < 10u && (px[2] & 0xffu) < 10u); /* BT.601's red */
    CHECK((px[3] >> 16 & 0xffu) > (px[3] & 0xffu));
    px[0] = 7;
    CHECK(!frame_from_yuy2(yuy2, 7, 2, 2, px) && px[0] == 7); /* a byte short: nothing written */
    CHECK(!frame_from_yuy2(yuy2, sizeof yuy2, 3, 2, px) && !frame_from_yuy2(yuy2, sizeof yuy2, 0, 2, px));
}

static void test_fit(void) {
    struct canvas_rect r = frame_fit(640, 480, (struct canvas_rect){0, 24, 800, 480});
    CHECK(r.w == 640 && r.h == 480 && r.x == 80 && r.y == 24);
    r = frame_fit(1920, 1080, (struct canvas_rect){0, 0, 640, 480});
    CHECK(r.w == 640 && r.h == 360 && r.x == 0 && r.y == 60);
    r = frame_fit(0, 480, (struct canvas_rect){5, 6, 640, 480});
    CHECK(r.w == 0 && r.h == 0);
}

static const struct frame_mode C922[] = {
    {FRAME_YUY2, 640, 480, 30}, {FRAME_YUY2, 1280, 720, 10}, {FRAME_YUY2, 1920, 1080, 5},
    {FRAME_MJPEG, 640, 480, 30}, {FRAME_MJPEG, 1280, 720, 60}, {FRAME_MJPEG, 1920, 1080, 30},
};

static void test_choices(void) {
    struct frame_mode out[FRAME_CHOICES], largest;
    CHECK(frame_choices(C922, 6, out) == 3u);
    CHECK(out[0].format == FRAME_YUY2 && out[0].width == 640);   /* uncompressed where it is fast */
    CHECK(out[1].format == FRAME_MJPEG && out[1].width == 1280); /* MJPEG where it is not */
    CHECK(out[2].format == FRAME_MJPEG && out[2].height == 1080);
    CHECK(frame_choices(C922, 2, out) == 2u && out[1].format == FRAME_YUY2); /* slow, but all there is */
    CHECK(frame_choices(C922, 0, out) == 0u);
    CHECK(frame_largest_jpeg(C922, 6, &largest) && largest.width == 1920);
    CHECK(!frame_largest_jpeg(C922, 3, &largest));
}

static void test_the_name(void) {
    struct tm when = {.tm_year = 126, .tm_mon = 11, .tm_mday = 29, .tm_hour = 15, .tm_min = 4, .tm_sec = 5};
    char name[FRAME_NAME];
    frame_photo_name(&when, name);
    CHECK(strcmp(name, "webcam-20261229-150405.jpg") == 0);
}

/* The JPEG unit's planes into pixels: every sample, or every second one each way. */
static void test_planes(void) {
    /* 4 x 2 of 4:2:2: grey levels across, the first pair of each row neutral, the second strongly red (Cr high) */
    static const uint8_t luma[2][4] = {{0, 255, 128, 128}, {64, 64, 200, 200}};
    static const uint8_t chroma[2][4] = {{128, 128, 128, 255}, {128, 128, 128, 0}};
    struct frame_planes p = {&luma[0][0], &chroma[0][0], 4, 2, 4, 4, 2, 1};
    uint32_t px[8] = {7, 7, 7, 7, 7, 7, 7, 7};
    CHECK(frame_from_planes(&p, 4, 2, px));
    CHECK(px[0] == 0xff000000u && px[1] == 0xffffffffu); /* full range: 0 is black and 255 white */
    CHECK((px[2] >> 16 & 0xffu) == 255u && (px[2] & 0xffu) == 128u && (px[2] >> 8 & 0xffu) < 60u); /* red */
    CHECK((px[6] >> 16 & 0xffu) < 30u && (px[6] >> 8 & 0xffu) > 250u);                          /* Cr low: green */
    CHECK(px[4] == 0xff404040u);
    px[0] = px[1] = px[2] = 7;
    CHECK(frame_from_planes(&p, 2, 1, px) && px[0] == 0xff000000u && (px[1] >> 16 & 0xffu) == 255u && px[2] == 7); /* 2 x 1 */
    CHECK(frame_from_planes(&p, 3, 2, px) && px[0] == 0xff000000u && px[1] == 0xffffffffu && (px[2] >> 16 & 0xffu) == 255u); /* samples 0, 1, 2 */
    p.chroma_down = 2; /* 4:2:0: both rows use the first row of chroma */
    CHECK(frame_from_planes(&p, 4, 2, px) && (px[6] >> 16 & 0xffu) == 255u);
    px[0] = 7;
    CHECK(!frame_from_planes(&p, 0, 2, px) && !frame_from_planes(&p, 5, 2, px) && !frame_from_planes(&p, 4, 3, px) && px[0] == 7);
    p.chroma_across = 0;
    CHECK(!frame_from_planes(&p, 4, 2, px));
    CHECK(frame_halvings_for(1920, 1080, 640, 360) == 1 && frame_halvings_for(1920, 1080, 480, 270) == 2 && frame_halvings_for(1280, 720, 640, 360) == 1);
    CHECK(frame_halvings_for(1920, 1080, 1000, 500) == 0 && frame_halvings_for(1920, 1080, 10, 10) == 3 && frame_halvings_for(1920, 1080, 0, 0) == 0);
}

int main(void) {
    test_planes();
    test_yuy2();
    test_fit();
    test_choices();
    test_the_name();
    printf(failures == 0 ? "PASS\n" : "FAIL: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
