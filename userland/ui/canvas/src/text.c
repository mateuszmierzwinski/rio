#include "text.h"
#include "list.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wcast-qual"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

#define REPLACEMENT 0xfffdu

static const stbtt_fontinfo *info_of(const struct canvas_font *f) {
    return f->info;
}

int canvas_font_load(struct canvas_font *f, const uint8_t *ttf, size_t bytes) {
    int offset = ttf != NULL && bytes >= 12u ? stbtt_GetFontOffsetForIndex(ttf, 0) : -1;
    memset(f, 0, sizeof *f);
    if (offset < 0 || (size_t)offset >= bytes) {
        return -1;
    }
    f->info = calloc(1, sizeof *f->info);
    if (f->info == NULL || !stbtt_InitFont(f->info, ttf, offset)) {
        canvas_font_free(f);
        return -1;
    }
    f->data = ttf, f->bytes = bytes, f->number = CANVAS_FONTS;
    return 0;
}

bool canvas_font_is(struct canvas_font *f, const char *path) {
    static const char *const names[CANVAS_FONTS] = {
        [CANVAS_FONT_GO] = "Go-Regular.ttf", [CANVAS_FONT_GO_BOLD] = "Go-Bold.ttf",
        [CANVAS_FONT_GO_MONO] = "Go-Mono.ttf", [CANVAS_FONT_INTER] = "Inter-Medium.ttf"};
    const char *slash = strrchr(path, '/'), *name = slash != NULL ? slash + 1 : path;
    f->number = CANVAS_FONTS;
    for (uint32_t i = 0; i < CANVAS_FONTS; i++) {
        if (strcmp(name, names[i]) == 0) {
            f->number = i;
        }
    }
    return f->number != CANVAS_FONTS;
}

void canvas_font_free(struct canvas_font *f) {
    free(f->info);
    f->info = NULL;
}

/* A continuation byte's six bits, or -1 for a byte that is not one. */
static int32_t continuation(unsigned char b) {
    return (b & 0xc0u) == 0x80u ? (int32_t)(b & 0x3fu) : -1;
}

/* How many bytes a sequence starting with b has, and its lead bits; 0 for a
 * byte that starts none. */
static uint32_t lead(unsigned char b, uint32_t *bits) {
    if (b < 0x80u) {
        *bits = b;
        return 1;
    }
    if (b >= 0xc2u && b < 0xe0u) {
        *bits = b & 0x1fu;
        return 2;
    }
    if (b >= 0xe0u && b < 0xf0u) {
        *bits = b & 0x0fu;
        return 3;
    }
    *bits = b & 0x07u;
    return b >= 0xf0u && b < 0xf5u ? 4u : 0u;
}

/* The smallest code point each length may carry: anything less was overlong. */
static const uint32_t least[5] = {0, 0, 0x80u, 0x800u, 0x10000u};

uint32_t canvas_utf8_next(const char **s, size_t *left) {
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t cp = 0, n;
    if (*left == 0 || p[0] == 0) {
        return 0;
    }
    n = lead(p[0], &cp);
    for (uint32_t i = 1; i < n; i++) {
        int32_t more = i < *left ? continuation(p[i]) : -1;
        if (more < 0) {
            n = 0;
            break;
        }
        cp = cp << 6 | (uint32_t)more;
    }
    if (n == 0 || cp < least[n] || cp > 0x10ffffu || (cp >= 0xd800u && cp < 0xe000u)) {
        (*s)++, (*left)--;
        return REPLACEMENT;
    }
    *s += n, *left -= n;
    return cp;
}

/* The advance from code point a to b (b 0: none), in pixels. */
static float advance(const struct canvas_font *f, float scale, uint32_t a, uint32_t b) {
    int adv = 0, bearing = 0;
    stbtt_GetCodepointHMetrics(info_of(f), (int)a, &adv, &bearing);
    return ((float)adv + (b != 0 ? (float)stbtt_GetCodepointKernAdvance(info_of(f), (int)a, (int)b) : 0.0f)) * scale;
}

int32_t canvas_text_width(const struct canvas_font *f, float px, const char *utf8) {
    float scale = stbtt_ScaleForPixelHeight(info_of(f), px), x = 0.0f;
    size_t left = strlen(utf8);
    uint32_t cp = canvas_utf8_next(&utf8, &left);
    while (cp != 0) {
        uint32_t next = canvas_utf8_next(&utf8, &left);
        x += advance(f, scale, cp, next);
        cp = next;
    }
    return (int32_t)ceilf(x);
}

/* A glyph's coverage drawn in `color` with its box's top left at (x, y). */
static void blend_glyph(struct canvas *c, const uint8_t *alpha, int32_t w, int32_t h, int32_t x, int32_t y,
                        canvas_color color) {
    struct canvas_rect box = canvas_clip(c, (struct canvas_rect){x, y, w, h});
    for (int32_t gy = box.y; gy < box.y + box.h; gy++) {
        uint32_t *row = c->px + (int64_t)gy * c->stride;
        for (int32_t gx = box.x; gx < box.x + box.w; gx++) {
            uint32_t a = alpha[(gy - y) * w + (gx - x)];
            if (a != 0) {
                uint32_t rb = ((color & 0x00ff00ffu) * a + 0x00800080u) >> 8 & 0x00ff00ffu;
                uint32_t ag = ((color >> 8 & 0x00ff00ffu) * a + 0x00800080u) & 0xff00ff00u;
                row[gx] = canvas_over(rb | ag, row[gx]);
            }
        }
    }
}

bool canvas_glyph_coverage(const struct canvas_font *f, uint32_t cp, float px, float shift, uint8_t *alpha,
                           struct canvas_rect *box) {
    float scale = stbtt_ScaleForPixelHeight(info_of(f), px);
    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBoxSubpixel(info_of(f), (int)cp, scale, scale, shift, 0.0f, &x0, &y0, &x1, &y1);
    if (x1 - x0 <= 0 || y1 - y0 <= 0 || x1 - x0 > CANVAS_GLYPH_MAX || y1 - y0 > CANVAS_GLYPH_MAX) {
        return false; /* a space, or past the glyph box: nothing to draw */
    }
    stbtt_MakeCodepointBitmapSubpixel(info_of(f), alpha, x1 - x0, y1 - y0, x1 - x0, scale, scale, shift, 0.0f,
                                      (int)cp);
    *box = (struct canvas_rect){x0, y0, x1 - x0, y1 - y0};
    return true;
}

float canvas_glyph_advance(const struct canvas_font *f, float px, uint32_t a, uint32_t b) {
    return advance(f, stbtt_ScaleForPixelHeight(info_of(f), px), a, b);
}

/* One glyph at pen position (x, baseline y), its sub-pixel offset kept. */
static void draw_glyph(struct canvas *c, const struct canvas_font *f, float px, float x, int32_t y, uint32_t cp,
                       canvas_color color) {
    static uint8_t alpha[CANVAS_GLYPH_MAX * CANVAS_GLYPH_MAX]; /* one thread draws: displayd's */
    struct canvas_rect box;
    if (canvas_glyph_coverage(f, cp, px, x - floorf(x), alpha, &box)) {
        blend_glyph(c, alpha, box.w, box.h, (int32_t)floorf(x) + box.x, y + box.y, color);
    }
}

int32_t canvas_text(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *utf8,
                    canvas_color color) {
    if (canvas_say_text(c, f, x, y, px, utf8, color)) {
        return x + canvas_text_width(f, px, utf8); /* where the words end, with nothing drawn */
    }
    float scale = stbtt_ScaleForPixelHeight(info_of(f), px), pen = (float)x;
    size_t left = strlen(utf8);
    uint32_t cp = canvas_utf8_next(&utf8, &left);
    while (cp != 0) {
        uint32_t next = canvas_utf8_next(&utf8, &left);
        draw_glyph(c, f, px, pen, y, cp, color);
        pen += advance(f, scale, cp, next);
        cp = next;
    }
    return (int32_t)ceilf(pen);
}

int32_t canvas_text_pitched(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px,
                            int32_t pitch, const char *utf8, canvas_color color) {
    size_t left = strlen(utf8);
    bool only;
    if (pitch <= 0) {
        return canvas_text(c, f, x, y, px, utf8, color);
    }
    only = canvas_say_text_pitched(c, f, x, y, px, pitch, utf8, color);
    for (uint32_t cp = canvas_utf8_next(&utf8, &left); cp != 0; cp = canvas_utf8_next(&utf8, &left)) {
        if (!only) {
            draw_glyph(c, f, px, (float)x, y, cp, color);
        }
        x += pitch;
    }
    return x;
}
