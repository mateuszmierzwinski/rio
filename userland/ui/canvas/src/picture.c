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

int picture_decode(const uint8_t *bytes, size_t n, struct canvas *out) {
    int w = 0, h = 0, channels = 0;
    uint8_t *rgba = size_is_allowed(bytes, n) ? stbi_load_from_memory(bytes, (int)n, &w, &h, &channels, 4) : NULL;
    uint32_t *px = rgba != NULL ? malloc((size_t)w * (size_t)h * sizeof *px) : NULL;
    if (px == NULL) {
        stbi_image_free(rgba);
        return -1;
    }
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) { /* a wallpaper is opaque: its alpha is not asked */
        px[i] = 0xff000000u | (uint32_t)rgba[i * 4u] << 16 | (uint32_t)rgba[i * 4u + 1u] << 8 | rgba[i * 4u + 2u];
    }
    stbi_image_free(rgba);
    *out = (struct canvas){px, w, h, w};
    return 0;
}

int picture_load(const char *path, struct canvas *out) {
    FILE *f = fopen(path, "rb");
    long size = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *bytes = size > 0 && (unsigned long)size <= PICTURE_FILE_MAX && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)size) : NULL;
    int rc = -1;
    if (bytes != NULL && fread(bytes, 1, (size_t)size, f) == (size_t)size) {
        rc = picture_decode(bytes, (size_t)size, out);
    }
    free(bytes);
    if (f != NULL) {
        fclose(f);
    }
    return rc;
}
