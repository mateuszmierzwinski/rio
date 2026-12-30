/* fbgeom: the board's geometry read and accepted, lies refused, the pixels taken as an opaque picture. */
#include "fbgeom.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

static void put(uint8_t *bytes, size_t at, uint32_t value) {
    bytes[at] = (uint8_t)value, bytes[at + 1] = (uint8_t)(value >> 8), bytes[at + 2] = (uint8_t)(value >> 16),
    bytes[at + 3] = (uint8_t)(value >> 24);
}

static struct fb_geometry xrgb(uint32_t width, uint32_t height, uint32_t stride, uint32_t length) {
    return (struct fb_geometry){width, height, 32, 16, 8, 0, stride, length};
}

static void test_the_structures_are_read(void) {
    uint8_t var[FB_VAR_BYTES] = {0}, fix[FB_FIX_BYTES] = {0};
    struct fb_geometry g;
    put(var, 0, 1280), put(var, 4, 720), put(var, 24, 32), put(var, 32, 16), put(var, 44, 8), put(var, 56, 0);
    put(fix, 48, 5120), put(fix, 24, 5120u * 720u);
    g = fb_geometry_parse(var, fix);
    CHECK(g.width == 1280 && g.height == 720 && g.bits == 32 && g.red_at == 16 && g.green_at == 8 && g.blue_at == 0);
    CHECK(g.stride == 5120 && g.length == 5120u * 720u && fb_geometry_ok(&g));
}

static void test_other_layouts_and_lies_are_refused(void) {
    struct fb_geometry sixteen = {640, 480, 16, 11, 5, 0, 1280, 1280 * 480}, bgr = {640, 480, 32, 0, 8, 16, 2560, 2560 * 480};
    struct fb_geometry narrow = xrgb(640, 480, 100, 2560 * 480), short_of = xrgb(640, 480, 2560, 4096);
    struct fb_geometry none = xrgb(0, 480, 2560, 2560 * 480), flat = xrgb(640, 0, 2560, 2560 * 480);
    struct fb_geometry wide = xrgb(8193, 2, 8193 * 4, 8193 * 4 * 2), many = xrgb(8192, 8192, 32768, 0xffffffffu);
    CHECK(!fb_geometry_ok(&sixteen) && !fb_geometry_ok(&bgr) && !fb_geometry_ok(&narrow) && !fb_geometry_ok(&short_of));
    CHECK(!fb_geometry_ok(&none) && !fb_geometry_ok(&flat) && !fb_geometry_ok(&wide) && !fb_geometry_ok(&many));
}

static void test_the_pixels_are_taken_opaque(void) {
    struct fb_geometry g = xrgb(2, 2, 12, 24); /* rows a pixel longer than the picture */
    uint8_t bytes[24];
    struct canvas out = {NULL, 0, 0, 0};
    memset(bytes, 0xee, sizeof bytes);
    put(bytes, 0, 0x00112233u), put(bytes, 4, 0x00445566u), put(bytes, 12, 0x7f778899u), put(bytes, 16, 0xffaabbccu);
    CHECK(fb_picture(&g, bytes, sizeof bytes, &out));
    CHECK(out.width == 2 && out.height == 2 && out.stride == 2);
    CHECK(out.px[0] == 0xff112233u && out.px[1] == 0xff445566u && out.px[2] == 0xff778899u && out.px[3] == 0xffaabbccu);
    free(out.px);
}

static void test_no_picture_from_too_little(void) {
    struct fb_geometry g = xrgb(2, 2, 8, 16), bad = xrgb(0, 2, 8, 16);
    uint8_t bytes[16] = {0};
    struct canvas out = {NULL, 7, 7, 7};
    CHECK(!fb_picture(&g, bytes, 15, &out) && !fb_picture(&g, NULL, 16, &out) && !fb_picture(&bad, bytes, 16, &out));
    CHECK(out.px == NULL && out.width == 7);
}

int main(void) {
    RUN(test_the_structures_are_read);
    RUN(test_other_layouts_and_lies_are_refused);
    RUN(test_the_pixels_are_taken_opaque);
    RUN(test_no_picture_from_too_little);
    return check_failures != 0;
}
