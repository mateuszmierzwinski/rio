/* A picture file decoded (picture.h): a real PNG and a real JPEG, and what is
 * refused: files that claim too much, that end early, that are not pictures.
 * The bytes were made with Pillow; the test reads nothing from the disk. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "picture.h"

static const uint8_t png_4x2[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,4,0,0,0,2,8,2,0,0,0,240,202,234,52,0,0,0,34,73,68,65,84,120,156,99,248,207,192,192,240,159,129,129,225,255,255,255,255,25,184,68,228,52,140,108,220,2,162,24,24,24,0,119,102,7,189,107,62,247,42,0,0,0,0,73,69,78,68,174,66,96,130};
static const uint8_t jpeg_16x16[] = {255,216,255,224,0,16,74,70,73,70,0,1,1,0,0,1,0,1,0,0,255,219,0,67,0,2,1,1,1,1,1,2,1,1,1,2,2,2,2,2,4,3,2,2,2,2,5,4,4,3,4,6,5,6,6,6,5,6,6,6,7,9,8,6,7,9,7,6,6,8,11,8,9,10,10,10,10,10,6,8,11,12,11,10,12,9,10,10,10,255,219,0,67,1,2,2,2,2,2,2,5,3,3,5,10,7,6,7,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,255,192,0,17,8,0,16,0,16,3,1,34,0,2,17,1,3,17,1,255,196,0,31,0,0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0,0,1,2,3,4,5,6,7,8,9,10,11,255,196,0,181,16,0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125,1,2,3,0,4,17,5,18,33,49,65,6,19,81,97,7,34,113,20,50,129,145,161,8,35,66,177,193,21,82,209,240,36,51,98,114,130,9,10,22,23,24,25,26,37,38,39,40,41,42,52,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,225,226,227,228,229,230,231,232,233,234,241,242,243,244,245,246,247,248,249,250,255,196,0,31,1,0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0,0,1,2,3,4,5,6,7,8,9,10,11,255,196,0,181,17,0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119,0,1,2,3,17,4,5,33,49,6,18,65,81,7,97,113,19,34,50,129,8,20,66,145,161,177,193,9,35,51,82,240,21,98,114,209,10,22,36,52,225,37,241,23,24,25,26,38,39,40,41,42,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,130,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,226,227,228,229,230,231,232,233,234,242,243,244,245,246,247,248,249,250,255,218,0,12,3,1,0,2,17,3,17,0,63,0,249,126,138,40,175,196,207,245,0,255,217};
static const uint8_t png_see_through[] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xf4, 0x22, 0x7f, 0x8a, 0x00, 0x00, 0x00, 0x11, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xd0, 0xc0, 0xf0, 0x9f, 0x81, 0x01, 0x00, 0x0d, 0x7e, 0x02, 0x7f, 0x21, 0xdf, 0xa9, 0x98, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82}; /* red at half alpha, green fully clear */
static const uint8_t png_claims_60000[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,234,96,0,0,234,96,8,2,0,0,0,15,176,226,21,0,0,0,11,73,68,65,84,120,156,99,96,128,1,0,0,10,0,1,127,128,116,94,0,0,0,0,73,69,78,68,174,66,96,130};
static const uint8_t png_claims_8000[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,31,64,0,0,31,64,8,2,0,0,0,137,147,58,163,0,0,0,11,73,68,65,84,120,156,99,96,128,1,0,0,10,0,1,127,128,116,94,0,0,0,0,73,69,78,68,174,66,96,130};

static void test_a_png_and_a_jpeg(void) {
    struct canvas c = {0};
    CHECK(picture_decode(png_4x2, sizeof png_4x2, &c) == 0 && c.width == 4 && c.height == 2 && c.stride == 4);
    CHECK(c.px[0] == 0xffff0000u && c.px[1] == 0xff00ff00u && c.px[2] == 0xff0000ffu && c.px[3] == 0xffffffffu);
    CHECK(c.px[4] == 0xff0a141eu && c.px[7] == 0xff000000u);
    free(c.px);
    c = (struct canvas){0};
    CHECK(picture_decode(jpeg_16x16, sizeof jpeg_16x16, &c) == 0 && c.width == 16 && c.height == 16);
    CHECK((c.px[0] >> 24) == 0xffu && ((c.px[0] >> 16) & 0xffu) > 180u && ((c.px[0] >> 8) & 0xffu) < 70u); /* red, as JPEG keeps it */
    free(c.px);
}

/* Refused, with the canvas left alone and nothing read past the bytes given
 * (the sanitizers watch): a picture that claims more than is allowed, one cut
 * short at every length (which gives nothing, or the whole picture when only
 * its end mark is gone), and bytes that are no picture. */
static void test_what_is_refused(void) {
    struct canvas c = {.width = -7};
    uint8_t junk[512];
    {
        struct canvas icon = {0};
        CHECK(picture_decode_see_through(png_see_through, sizeof png_see_through, &icon) == 0 && icon.width == 2 && icon.height == 1);
        CHECK(icon.px[0] == 0x80800000u && icon.px[1] == 0u); /* alpha kept, colour times alpha; clear is nothing at all */
        free(icon.px);
        CHECK(picture_decode(png_see_through, sizeof png_see_through, &icon) == 0 && icon.px[0] == 0xffff0000u && icon.px[1] == 0xff00ff00u);
        free(icon.px);
        CHECK(picture_decode_see_through(png_claims_60000, sizeof png_claims_60000, &icon) == -1);
    }
    CHECK(picture_decode(png_claims_60000, sizeof png_claims_60000, &c) == -1 && c.width == -7);
    CHECK(picture_decode(png_claims_8000, sizeof png_claims_8000, &c) == -1); /* 64 megapixels: inside the side, past the pixels */
    CHECK(picture_decode(png_4x2, 0, &c) == -1 && picture_decode((const uint8_t *)"", 0, &c) == -1);
    for (size_t n = 1; n < sizeof png_4x2; n++) {
        uint8_t *cut = malloc(n); /* exactly n bytes: a read past them is caught */
        struct canvas got = {0};
        memcpy(cut, png_4x2, n);
        if (picture_decode(cut, n, &got) == 0) { /* cut after its last pixel (the end mark gone): still the picture */
            CHECK(got.width == 4 && got.height == 2 && n > sizeof png_4x2 - 16u);
            free(got.px);
        }
        free(cut);
    }
    for (size_t n = 1; n < sizeof jpeg_16x16; n += 7) {
        uint8_t *cut = malloc(n);
        struct canvas got = {0};
        memcpy(cut, jpeg_16x16, n);
        if (picture_decode(cut, n, &got) == 0) { /* a JPEG cut late may still give a picture: then it is whole */
            CHECK(got.width == 16 && got.height == 16);
            free(got.px);
        }
        free(cut);
    }
    srand(5);
    for (int round = 0; round < 3000; round++) {
        struct canvas got = {0};
        size_t n = (size_t)(rand() % (int)sizeof junk) + 1u;
        memcpy(junk, round % 2 == 0 ? png_4x2 : jpeg_16x16, n < sizeof png_4x2 ? n : sizeof png_4x2);
        for (int k = 0; k < 6; k++) junk[(size_t)rand() % n] = (uint8_t)rand(); /* a real header, damaged */
        if (picture_decode(junk, n, &got) == 0) {
            CHECK(got.width > 0 && got.width <= PICTURE_SIDE_MAX && got.px != NULL);
            free(got.px);
        }
    }
    CHECK(picture_load("/nonexistent/picture.png", &c) == -1 && c.width == -7);
}

int main(void) {
    RUN(test_a_png_and_a_jpeg);
    RUN(test_what_is_refused);
    return check_failures != 0;
}
