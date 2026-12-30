#include "fbgeom.h"

#include <stdlib.h>
#include <string.h>

/* Where the fields stand in the two structures (Linux's layout, 64-bit). */
enum { VAR_XRES = 0, VAR_YRES = 4, VAR_BITS = 24, VAR_RED = 32, VAR_GREEN = 44, VAR_BLUE = 56, FIX_LENGTH = 24, FIX_STRIDE = 48 };

static uint32_t word_at(const uint8_t *bytes, size_t at) {
    return (uint32_t)bytes[at] | (uint32_t)bytes[at + 1] << 8 | (uint32_t)bytes[at + 2] << 16 | (uint32_t)bytes[at + 3] << 24;
}

struct fb_geometry fb_geometry_parse(const uint8_t var[FB_VAR_BYTES], const uint8_t fix[FB_FIX_BYTES]) {
    return (struct fb_geometry){
        .width = word_at(var, VAR_XRES), .height = word_at(var, VAR_YRES), .bits = word_at(var, VAR_BITS),
        .red_at = word_at(var, VAR_RED), .green_at = word_at(var, VAR_GREEN), .blue_at = word_at(var, VAR_BLUE),
        .stride = word_at(fix, FIX_STRIDE), .length = word_at(fix, FIX_LENGTH),
    };
}

static bool is_xrgb(const struct fb_geometry *g) {
    return g->bits == 32 && g->red_at == 16 && g->green_at == 8 && g->blue_at == 0;
}

static bool is_a_screen(const struct fb_geometry *g) {
    return g->width >= 1 && g->height >= 1 && g->width <= FB_SIDE_MAX && g->height <= FB_SIDE_MAX &&
           (uint64_t)g->width * g->height <= FB_PIXELS_MAX;
}

bool fb_geometry_ok(const struct fb_geometry *g) {
    return is_xrgb(g) && is_a_screen(g) && (uint64_t)g->stride >= (uint64_t)g->width * 4u &&
           (uint64_t)g->stride * g->height <= g->length;
}

bool fb_picture(const struct fb_geometry *g, const uint8_t *bytes, size_t n, struct canvas *out) {
    uint32_t *px;
    if (!fb_geometry_ok(g) || bytes == NULL || (uint64_t)g->stride * g->height > n) {
        return false;
    }
    px = malloc((size_t)g->width * g->height * 4u);
    if (px == NULL) {
        return false;
    }
    for (uint32_t y = 0; y < g->height; y++) {
        uint32_t *row = px + (size_t)y * g->width;
        memcpy(row, bytes + (size_t)y * g->stride, (size_t)g->width * 4u);
        for (uint32_t x = 0; x < g->width; x++) {
            row[x] |= 0xff000000u; /* the fourth byte is padding there, alpha here */
        }
    }
    *out = (struct canvas){px, (int32_t)g->width, (int32_t)g->height, (int32_t)g->width};
    return true;
}
