/* uvc: a real camera's descriptors read, a format settled, pictures put together from payloads. */
#include "core/uvc.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"
#include "uvc_c922.h"

static struct uvc_camera cam;

static void test_the_camera_is_read(void) {
    const struct uvc_frame *f;
    KTEST_CHECK(uvc_parse(C922_CONFIGURATION, sizeof C922_CONFIGURATION, &cam) == KERR_OK);
    KTEST_CHECK(cam.configuration == 1 && cam.interface == 1 && cam.frames == 36u && cam.alts == 11u);
    KTEST_CHECK(cam.control_interface == 0 && cam.camera_terminal == 1 && cam.exposure_priority); /* it may slow in dim light */
    f = uvc_frame_of(&cam, UVC_MJPEG, 1280, 720);
    KTEST_CHECK(f != NULL && f->format_index == 2 && f->frame_index == 15 && f->max_bytes == 1843200u);
    KTEST_CHECK(f != NULL && f->intervals == 8 && f->interval[0] == 166666u);
    f = uvc_frame_of(&cam, UVC_YUY2, 640, 480);
    KTEST_CHECK(f != NULL && f->format_index == 1 && f->frame_index == 1 && f->interval[0] == 333333u);
    KTEST_CHECK(uvc_frame_of(&cam, UVC_MJPEG, 641, 480) == NULL);
}

static void test_intervals(void) {
    const struct uvc_frame *f = uvc_frame_of(&cam, UVC_MJPEG, 1280, 720);
    KTEST_CHECK(uvc_interval_for(f, 30) == 333333u);
    KTEST_CHECK(uvc_interval_for(f, 60) == 166666u);
    KTEST_CHECK(uvc_interval_for(f, 25) == 416666u); /* the next it has that is not faster: 24 a second */
    KTEST_CHECK(uvc_interval_for(f, 1) == 2000000u); /* nothing so slow: its slowest, 5 a second */
    KTEST_CHECK(uvc_interval_for(f, 1000) == 166666u);
}

static void test_the_settings(void) {
    const struct uvc_alt *a = uvc_alt_for(&cam, 900, 1);
    KTEST_CHECK(a != NULL && a->setting == 6 && a->max_packet == 944 && a->transactions == 1 && a->endpoint == 0x81);
    a = uvc_alt_for(&cam, 100, 1);
    KTEST_CHECK(a != NULL && a->setting == 1 && a->max_packet == 192);
    KTEST_CHECK(uvc_alt_for(&cam, 2000, 1) == NULL);
    a = uvc_alt_for(&cam, 2000, 3);
    KTEST_CHECK(a != NULL && a->setting == 10 && a->transactions == 3);
    KTEST_CHECK(uvc_alt_for(&cam, 4000, 3) == NULL);
}

static void test_the_probe(void) {
    uint8_t block[UVC_PROBE_BYTES];
    uint32_t frame = 0, payload = 0;
    uvc_probe(uvc_frame_of(&cam, UVC_MJPEG, 640, 480), 333333u, block);
    KTEST_CHECK(block[0] == 1 && block[2] == 2 && block[3] == 1 && block[4] == 0x15 && block[5] == 0x16 && block[6] == 0x05);
    memset(block, 0, sizeof block);
    block[18] = 0x00, block[19] = 0x60, block[20] = 0x09; /* 614400 */
    block[22] = 0xb0, block[23] = 0x03;                   /* 944 */
    KTEST_CHECK(uvc_probe_answer(block, sizeof block, &frame, &payload) && frame == 614400u && payload == 944u);
    KTEST_CHECK(!uvc_probe_answer(block, 25, &frame, &payload));
    memset(block, 0, sizeof block);
    KTEST_CHECK(!uvc_probe_answer(block, sizeof block, &frame, &payload));
}

static uint8_t picture[64];

static void test_a_picture_from_payloads(void) {
    struct uvc_assembler a = {.frame = picture, .room = sizeof picture};
    static const uint8_t first[] = {2, 0x00, 'a', 'b', 'c'}, empty[] = {2, 0x00}, last[] = {12, 0x8e, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'd'};
    static const uint8_t next[] = {2, 0x03, 'x'};
    KTEST_CHECK(!uvc_take_payload(&a, first, sizeof first));
    KTEST_CHECK(!uvc_take_payload(&a, empty, sizeof empty));
    KTEST_CHECK(uvc_take_payload(&a, last, sizeof last) && a.bytes == 4 && memcmp(picture, "abcd", 4) == 0);
    KTEST_CHECK(uvc_take_payload(&a, next, sizeof next) && a.bytes == 1 && picture[0] == 'x');
    KTEST_CHECK(a.pictures == 2 && a.dropped == 0);
}

static void test_broken_pictures_are_dropped(void) {
    struct uvc_assembler a = {.frame = picture, .room = 4};
    static const uint8_t start[] = {2, 0x00, 'a', 'b'}, too_much[] = {2, 0x02, 'c', 'd', 'e'};
    static const uint8_t no_end[] = {2, 0x01, 'p'}, after[] = {2, 0x02, 'q'}, error[] = {2, 0x43, 'z'};
    static const uint8_t lying[] = {9, 0x02, 'a'}, tiny[] = {2};
    KTEST_CHECK(!uvc_take_payload(&a, start, sizeof start));
    KTEST_CHECK(!uvc_take_payload(&a, too_much, sizeof too_much)); /* five bytes into four: dropped */
    KTEST_CHECK(!uvc_take_payload(&a, no_end, sizeof no_end));     /* a picture that never ends... */
    KTEST_CHECK(uvc_take_payload(&a, after, sizeof after) && a.bytes == 1 && picture[0] == 'q'); /* ...gives way to the next */
    KTEST_CHECK(!uvc_take_payload(&a, error, sizeof error));       /* the camera's own error bit */
    KTEST_CHECK(!uvc_take_payload(&a, lying, sizeof lying) && !uvc_take_payload(&a, tiny, sizeof tiny));
    KTEST_CHECK(a.pictures == 1 && a.dropped == 3);
}

/* The copy inside the assembler, at every pair of alignments and many
 * lengths: what arrives is what was sent, and nothing beside it is touched. */
static void test_payloads_copy_whole_at_any_alignment(void) {
    static uint8_t packet[96], out[160];
    for (uint32_t from = 0; from < 8; from++) {
        for (uint32_t to = 0; to < 8; to++) {
            for (uint32_t n = 0; n <= 40; n++) {
                struct uvc_assembler a = {.frame = out + 8 + to, .room = 64};
                uint8_t *p = packet + from;
                memset(out, 0xee, sizeof out);
                p[0] = 2, p[1] = 0x02; /* a header of two bytes, and the picture ends here */
                for (uint32_t i = 0; i < n; i++) {
                    p[2 + i] = (uint8_t)(from * 31u + to * 7u + i + 1u);
                }
                KTEST_CHECK(uvc_take_payload(&a, p, 2u + n) == (n != 0) && (n == 0 || a.bytes == n));
                KTEST_CHECK(n == 0 || memcmp(out + 8 + to, p + 2, n) == 0);
                KTEST_CHECK(out[8 + to - 1] == 0xee && out[8 + to + n] == 0xee);
            }
        }
    }
}

static void test_hostile_descriptors(void) {
    static uint8_t cut[sizeof C922_CONFIGURATION];
    struct uvc_camera c;
    KTEST_CHECK(uvc_parse(C922_CONFIGURATION, 8, &c) == KERR_INVAL);
    KTEST_CHECK(uvc_parse(C922_CONFIGURATION, 200, &c) == KERR_NOENT); /* cut before any frame's endpoint */
    for (uint32_t len = 9; len < sizeof cut; len += 37) {
        (void)uvc_parse(C922_CONFIGURATION, len, &c); /* any cut: no read past it (the sanitizers watch) */
        KTEST_CHECK(c.frames <= UVC_FRAMES && c.alts <= UVC_ALTS);
    }
    memcpy(cut, C922_CONFIGURATION, sizeof cut);
    for (uint32_t i = 9; i < sizeof cut; i += 53) {
        cut[i] = 0xff; /* lengths and types that lie */
    }
    (void)uvc_parse(cut, sizeof cut, &c);
    KTEST_CHECK(c.frames <= UVC_FRAMES && c.alts <= UVC_ALTS);
}

int main(void) {
    KTEST_RUN(test_the_camera_is_read);
    KTEST_RUN(test_intervals);
    KTEST_RUN(test_the_settings);
    KTEST_RUN(test_the_probe);
    KTEST_RUN(test_a_picture_from_payloads);
    KTEST_RUN(test_broken_pictures_are_dropped);
    KTEST_RUN(test_payloads_copy_whole_at_any_alignment);
    KTEST_RUN(test_hostile_descriptors);
    return ktest_failures();
}
