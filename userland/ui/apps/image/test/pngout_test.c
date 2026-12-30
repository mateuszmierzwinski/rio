/* pngout: what is written is read back by the desktop's own picture reader
 * (picture.h, stb_image) as the same pixels, alpha included — an opaque
 * picture exactly, a see-through one as the reader premultiplies it — for
 * pictures of one stored block and of several; and the sizes not written. */
#include "pngout.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "picture.h"
#include "png.h"

/* A picture whose every pixel differs; `alpha` 0 asks for alphas of every kind, else that one. */
static uint32_t *patterned(int32_t width, int32_t height, uint32_t alpha) {
    uint32_t *px = malloc((size_t)width * (size_t)height * sizeof *px);
    for (int32_t i = 0; i < width * height; i++) {
        uint32_t v = (uint32_t)i * 2654435761u;
        px[i] = (alpha != 0 ? alpha : (v >> 24)) << 24 | (v & 0xffffffu);
    }
    return px;
}

/* A straight pixel as the reader gives it: its colours multiplied by its alpha. */
static uint32_t as_read(uint32_t straight) {
    return canvas_rgba((uint8_t)(straight >> 16), (uint8_t)(straight >> 8), (uint8_t)straight, (uint8_t)(straight >> 24));
}

static void there_and_back(int32_t width, int32_t height, uint32_t alpha) {
    uint32_t *px = patterned(width, height, alpha);
    struct canvas back = {0};
    size_t n = 0;
    uint8_t *file = pngout_encode(px, width, height, &n);
    CHECK(file != NULL && n != 0 && n == pngout_size(width, height));
    CHECK(file != NULL && picture_decode_see_through(file, n, &back) == 0 && back.width == width && back.height == height);
    for (int32_t i = 0; back.px != NULL && i < width * height; i++) {
        if (back.px[(i / width) * back.stride + i % width] != as_read(px[i])) {
            CHECK(back.px[(i / width) * back.stride + i % width] == as_read(px[i]));
            break;
        }
    }
    free(file), free(back.px), free(px);
}

static void test_read_back_with_alpha(void) {
    there_and_back(1, 1, 0xff);
    there_and_back(3, 2, 0xff);
    there_and_back(3, 2, 0);       /* alphas of every kind */
    there_and_back(17, 9, 0x80);
    there_and_back(64, 64, 0);
    there_and_back(200, 100, 0);   /* 80100 bytes of rows: two stored blocks */
    there_and_back(4096, 4, 0);    /* 65540 bytes: one block and five bytes */
    there_and_back(1, 300, 0);
}

static void test_alpha_is_in_the_file(void) {
    static const uint32_t px[2] = {0x00ff0000u, 0x40ffffffu};
    struct canvas back = {0};
    size_t n = 0;
    uint8_t *file = pngout_encode(px, 2, 1, &n);
    CHECK(file != NULL && file[25] == 6); /* IHDR's colour type: red, green, blue, alpha */
    CHECK(file != NULL && picture_decode_see_through(file, n, &back) == 0);
    CHECK(back.px != NULL && back.px[0] == 0u && back.px[1] == 0x40404040u);
    free(back.px), free(file);
}

static void test_sizes_not_written(void) {
    static const uint32_t px[1] = {0};
    size_t n = 5;
    CHECK(pngout_size(0, 4) == 0 && pngout_size(4, 0) == 0 && pngout_size(-1, -1) == 0);
    CHECK(pngout_size(PNG_SIDE_MAX + 1, 1) == 0 && pngout_size(PNG_SIDE_MAX, PNG_SIDE_MAX) == 0);
    CHECK(pngout_size(PNG_SIDE_MAX, 2048) != 0 && pngout_size(1, 1) == 8u + 25u + 12u + 2u + 5u + 5u + 4u + 12u);
    CHECK(pngout_encode(px, 0, 1, &n) == NULL && n == 0);
    CHECK(pngout_encode(NULL, 1, 1, &n) == NULL && n == 0);
    CHECK(pngout_encode(px, PNG_SIDE_MAX + 1, 1, &n) == NULL);
}

int main(void) {
    RUN(test_read_back_with_alpha);
    RUN(test_alpha_is_in_the_file);
    RUN(test_sizes_not_written);
    return check_failures != 0;
}
