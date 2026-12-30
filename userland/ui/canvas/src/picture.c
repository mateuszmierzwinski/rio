#include "picture.h"

#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION /* not STB_IMAGE_STATIC: GCC then warns of the formats left out, declared and never defined */
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS PICTURE_SIDE_MAX
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wcast-qual"
#include "stb_image.h"
#pragma GCC diagnostic pop

/* What the picture says its size is, judged before anything is decoded. */
static int size_is_allowed(const uint8_t *bytes, size_t n) {
    int w = 0, h = 0, channels = 0;
    if (n == 0 || n > PICTURE_FILE_MAX || stbi_info_from_memory(bytes, (int)n, &w, &h, &channels) == 0) {
        return 0;
    }
    return w > 0 && h > 0 && w <= PICTURE_SIDE_MAX && h <= PICTURE_SIDE_MAX &&
           (uint64_t)w * (uint64_t)h <= PICTURE_PIXELS_MAX;
}

/* A decoded pixel as the canvas keeps it: opaque, or with its alpha and its colours times that alpha. */
static uint32_t pixel_of(const uint8_t *rgba, bool see_through) {
    uint32_t a = see_through ? rgba[3] : 255u;
    return a << 24 | (rgba[0] * a + 127u) / 255u << 16 | (rgba[1] * a + 127u) / 255u << 8 | (rgba[2] * a + 127u) / 255u;
}

static int decode(const uint8_t *bytes, size_t n, struct canvas *out, bool see_through) {
    int w = 0, h = 0, channels = 0;
    uint8_t *rgba = size_is_allowed(bytes, n) ? stbi_load_from_memory(bytes, (int)n, &w, &h, &channels, 4) : NULL;
    uint32_t *px = rgba != NULL ? malloc((size_t)w * (size_t)h * sizeof *px) : NULL;
    if (px == NULL) {
        stbi_image_free(rgba);
        return -1;
    }
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
        px[i] = pixel_of(rgba + i * 4u, see_through);
    }
    stbi_image_free(rgba);
    *out = (struct canvas){px, w, h, w};
    return 0;
}

int picture_decode(const uint8_t *bytes, size_t n, struct canvas *out) {
    return decode(bytes, n, out, false); /* a wallpaper is opaque: its alpha is not asked */
}

int picture_decode_see_through(const uint8_t *bytes, size_t n, struct canvas *out) {
    return decode(bytes, n, out, true);
}

static int load(const char *path, struct canvas *out, bool see_through);

int picture_load(const char *path, struct canvas *out) {
    return load(path, out, false);
}

int picture_load_see_through(const char *path, struct canvas *out) {
    return load(path, out, true);
}

static int load(const char *path, struct canvas *out, bool see_through) {
    FILE *f = fopen(path, "rb");
    long size = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *bytes = size > 0 && (unsigned long)size <= PICTURE_FILE_MAX && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)size) : NULL;
    int rc = -1;
    if (bytes != NULL && fread(bytes, 1, (size_t)size, f) == (size_t)size) {
        rc = decode(bytes, (size_t)size, out, see_through);
    }
    free(bytes);
    if (f != NULL) {
        fclose(f);
    }
    return rc;
}
