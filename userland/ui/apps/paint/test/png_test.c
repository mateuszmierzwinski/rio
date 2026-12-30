/* png: the check sums against their known values, the file's shape, and
 * above all that what is written is read back by the desktop's own picture
 * reader (picture.h, stb_image) as the same pixels — from memory and from a
 * file, for pictures of one stored block, of exactly one, and of several. */
#include "png.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "picture.h"

#define GAP 3 /* pixels past a row's end that are not the picture's */

/* A picture whose every pixel differs from its neighbours, in rows longer than its width. */
static struct canvas patterned(int32_t width, int32_t height) {
    struct canvas c = {malloc((size_t)(width + GAP) * (size_t)height * sizeof(uint32_t)), width, height, width + GAP};
    for (int32_t y = 0; y < height; y++) {
        for (int32_t x = 0; x < width + GAP; x++) {
            uint32_t v = (uint32_t)x * 2654435761u ^ (uint32_t)y * 40503u;
            c.px[y * c.stride + x] = x < width ? 0xff000000u | (v & 0xffffffu) : 0x12345678u;
        }
    }
    return c;
}

static bool same_pixels(const struct canvas *a, const struct canvas *b) {
    if (a->width != b->width || a->height != b->height) {
        return false;
    }
    for (int32_t y = 0; y < a->height; y++) {
        if (memcmp(a->px + (size_t)y * (size_t)a->stride, b->px + (size_t)y * (size_t)b->stride, (size_t)a->width * 4u) != 0) {
            return false;
        }
    }
    return true;
}

/* A width x height picture encoded, its length what png_size says, and decoded again as the same pixels. */
static void there_and_back(int32_t width, int32_t height) {
    struct canvas c = patterned(width, height), back = {0};
    size_t n = 0;
    uint8_t *file = png_encode(&c, &n);
    CHECK(file != NULL && n != 0 && n == png_size(width, height));
    CHECK(file != NULL && picture_decode(file, n, &back) == 0 && same_pixels(&c, &back));
    free(file), free(back.px), free(c.px);
}

static void test_check_sums(void) {
    static const uint8_t digits[] = "123456789", word[] = "Wikipedia", end[] = "IEND";
    CHECK(png_crc32(0, digits, 9) == 0xcbf43926u);
    CHECK(png_crc32(0, end, 4) == 0xae426082u); /* every PNG file's last four bytes */
    CHECK(png_crc32(png_crc32(0, digits, 4), digits + 4, 5) == 0xcbf43926u); /* carried on */
    CHECK(png_crc32(0, digits, 0) == 0u);
    CHECK(png_adler32(1, word, 9) == 0x11e60398u);
    CHECK(png_adler32(png_adler32(1, word, 3), word + 3, 6) == 0x11e60398u);
    CHECK(png_adler32(1, word, 0) == 1u);
}

/* Adler-32 does not overflow on the worst bytes: its sums are taken modulo 65521 as it goes. */
static void test_adler_of_many_high_bytes(void) {
    size_t n = 1u << 20;
    uint8_t *bytes = malloc(n);
    uint64_t low = 1, high = 0;
    memset(bytes, 0xff, n);
    for (size_t i = 0; i < n; i++) {
        low = (low + 0xffu) % 65521u, high = (high + low) % 65521u;
    }
    CHECK(png_adler32(1, bytes, n) == (uint32_t)(high << 16 | low));
    free(bytes);
}

static void test_the_files_shape(void) {
    static const uint8_t begins[] = {137, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 2, 0, 0, 0, 1, 8, 2, 0, 0, 0};
    static const uint8_t ends[] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
    uint32_t px[2] = {0xff102030u, 0x80aabbccu}; /* the second not opaque: its alpha is not written */
    struct canvas c = {px, 2, 1, 2}, back = {0};
    size_t n = 0;
    uint8_t *file = png_encode(&c, &n);
    CHECK(file != NULL && n == 8u + 25u + 12u + (2u + 5u + 7u + 4u) + 12u && n == png_size(2, 1));
    CHECK(file != NULL && memcmp(file, begins, sizeof begins) == 0 && memcmp(file + n - sizeof ends, ends, sizeof ends) == 0);
    CHECK(file != NULL && memcmp(file + 33, "\0\0\0\x12IDAT\x78\x01\x01\x07\x00\xf8\xff", 15) == 0); /* one stored block, the last, of 7 bytes */
    CHECK(file != NULL && memcmp(file + 48, "\x00\x10\x20\x30\xaa\xbb\xcc", 7) == 0);                /* no filter; red, green, blue */
    CHECK(file != NULL && picture_decode(file, n, &back) == 0 && back.px[0] == 0xff102030u && back.px[1] == 0xffaabbccu);
    free(file), free(back.px);
}

static void test_pictures_there_and_back(void) {
    there_and_back(1, 1);
    there_and_back(4, 2);
    there_and_back(640, 480);  /* the program's own size: 15 stored blocks */
    there_and_back(1456, 15);  /* 65535 bytes of rows: exactly one full block */
    there_and_back(1456, 30);  /* exactly two */
    there_and_back(1024, 768); /* the largest the program takes */
    there_and_back(1, 3000);
    there_and_back(3000, 1);
}

static void test_what_is_not_written(void) {
    uint32_t px[1] = {0xffffffffu};
    struct canvas none = {NULL, 4, 4, 4}, flat = {px, 0, 1, 1}, tall = {px, 1, PNG_SIDE_MAX + 1, 1}, vast = {px, 8192, 8192, 8192};
    size_t n = 7;
    CHECK(png_encode(&none, &n) == NULL && n == 0);
    n = 7;
    CHECK(png_encode(&flat, &n) == NULL && n == 0);
    CHECK(png_encode(&tall, &n) == NULL && png_encode(&vast, &n) == NULL); /* nothing of theirs is read */
    CHECK(png_size(0, 5) == 0 && png_size(5, -1) == 0 && png_size(PNG_SIDE_MAX + 1, 1) == 0 && png_size(8192, 8192) == 0);
    CHECK(png_size(4096, 4096) != 0); /* 16 megapixels: the most picture.h reads back */
    errno = 0;
    CHECK(png_save(&none, "/nonexistent/x.png") == -1 && errno == EINVAL);
}

/* The folder a test may write in, as Bazel names it. */
static const char *folder(void) {
    const char *given = getenv("TEST_TMPDIR");
    return given != NULL ? given : "/tmp";
}

static void test_a_file_saved_and_loaded(void) {
    struct canvas c = patterned(300, 200), other = patterned(31, 17), back = {0};
    char path[512], part[530];
    snprintf(path, sizeof path, "%s/saved.png", folder());
    snprintf(part, sizeof part, "%s.part", path);
    CHECK(png_save(&c, path) == 0 && picture_load(path, &back) == 0 && same_pixels(&c, &back));
    CHECK(access(part, F_OK) != 0); /* the name it was written under is gone */
    free(back.px), back = (struct canvas){0};
    CHECK(png_save(&other, path) == 0 && picture_load(path, &back) == 0 && same_pixels(&other, &back)); /* over the one there */
    free(back.px), free(c.px), free(other.px);
}

static void test_a_file_that_cannot_be_saved(void) {
    struct canvas c = patterned(8, 8), back = {0};
    char path[512], kept[512], longest[2000];
    snprintf(path, sizeof path, "%s/no-such-folder/x.png", folder());
    errno = 0;
    CHECK(png_save(&c, path) == -1 && errno == ENOENT);
    memset(longest, 'a', sizeof longest - 1u), longest[0] = '/', longest[sizeof longest - 1u] = '\0';
    CHECK(png_save(&c, longest) == -1 && errno == ENAMETOOLONG);
    snprintf(kept, sizeof kept, "%s/kept.png", folder()); /* a save that fails leaves the file that was there */
    snprintf(path, sizeof path, "%s/kept.png/x.png", folder());
    CHECK(png_save(&c, kept) == 0 && png_save(&c, path) == -1 && errno == ENOTDIR);
    CHECK(picture_load(kept, &back) == 0 && same_pixels(&c, &back));
    free(back.px), free(c.px);
}

static void test_names(void) {
    char name[16] = "sketch", full[12] = "abcdefg", tight[12] = "abcdefgh", caps[16] = "OLD.PNG", bare[8] = "";
    CHECK(png_is_named("a.png") && png_is_named("/x/y.PNG") && png_is_named(".png") && png_is_named("a.Png"));
    CHECK(!png_is_named("a.jpg") && !png_is_named("png") && !png_is_named("") && !png_is_named("a.png ") && !png_is_named("a.pngx"));
    CHECK(png_name(name, sizeof name) && strcmp(name, "sketch.png") == 0);
    CHECK(png_name(name, sizeof name) && strcmp(name, "sketch.png") == 0); /* once is enough */
    CHECK(png_name(caps, sizeof caps) && strcmp(caps, "OLD.PNG") == 0);
    CHECK(png_name(full, sizeof full) && strcmp(full, "abcdefg.png") == 0); /* it just fits, with its end */
    CHECK(!png_name(tight, sizeof tight) && strcmp(tight, "abcdefgh") == 0); /* it does not: left alone */
    CHECK(png_name(bare, sizeof bare) && strcmp(bare, ".png") == 0);
}

int main(void) {
    RUN(test_check_sums);
    RUN(test_adler_of_many_high_bytes);
    RUN(test_the_files_shape);
    RUN(test_pictures_there_and_back);
    RUN(test_what_is_not_written);
    RUN(test_a_file_saved_and_loaded);
    RUN(test_a_file_that_cannot_be_saved);
    RUN(test_names);
    return check_failures != 0;
}
