#include "wallpaper.h"

#include <math.h>
#include <stdlib.h>

#include "effects.h"
#include "theme.h"

#define SMALL 8 /* the wallpaper is made at 1/SMALL of the screen */

struct field {
    float x, y, r; /* as shares of the small picture */
    uint8_t red, green, blue, alpha;
};

/* Light and shade over the frosty gradient: snow lit from the upper left,
 * deeper blue-grey toward the lower right. */
static const struct field fields[] = {
    {0.20f, 0.18f, 0.35f, 255, 255, 255, 150}, {0.62f, 0.10f, 0.30f, 236, 244, 250, 140},
    {0.80f, 0.55f, 0.32f, 150, 178, 200, 110}, {0.35f, 0.80f, 0.30f, 170, 196, 214, 100},
    {0.55f, 0.45f, 0.22f, 255, 255, 255, 90},  {0.95f, 0.95f, 0.30f, 120, 150, 176, 90},
};

/* The ground: one colour at the top going evenly to another at the foot. */
static void gradient(struct canvas *c, struct theme_rgb top, struct theme_rgb foot) {
    for (int32_t y = 0; y < c->height; y++) {
        int32_t t = y * 255 / (c->height > 1 ? c->height - 1 : 1);
        canvas_fill(c, (struct canvas_rect){0, y, c->width, 1},
                    canvas_rgba((uint8_t)(top.r + (foot.r - top.r) * t / 255), (uint8_t)(top.g + (foot.g - top.g) * t / 255),
                                (uint8_t)(top.b + (foot.b - top.b) * t / 255), 255));
    }
}

static void paint_fields(struct canvas *c, const struct field *all, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const struct field *f = &all[i];
        int32_t r = (int32_t)(f->r * (float)c->height), x = (int32_t)(f->x * (float)c->width) - r;
        int32_t y = (int32_t)(f->y * (float)c->height) - r;
        canvas_round_rect(c, (struct canvas_rect){x, y, 2 * r, 2 * r}, r,
                          canvas_rgba(f->red, f->green, f->blue, f->alpha));
    }
}

/* Frost, or stars: fine white specks at full size, from a fixed seed (the
 * same picture every time), one for every `sparse` pixels of the top
 * `share` of the picture. */
static void specks(struct canvas *c, uint32_t sparse, float share) {
    uint32_t seed = 0x9e3779b9u, n = (uint32_t)(c->width * c->height) / sparse;
    uint32_t rows = (uint32_t)((float)c->height * share);
    if (rows == 0) {
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        seed = seed * 1664525u + 1013904223u;
        int32_t x = (int32_t)((seed >> 8) % (uint32_t)c->width);
        seed = seed * 1664525u + 1013904223u;
        int32_t y = (int32_t)((seed >> 8) % rows);
        uint8_t a = (uint8_t)(40u + (seed >> 26));
        canvas_fill_over(c, (struct canvas_rect){x, y, 1 + (int32_t)(seed >> 31), 1}, canvas_rgba(255, 255, 255, a));
    }
}

/* The small picture blurred by `radius` and scaled up into a new screen-sized canvas. */
static int scaled_up(const struct canvas *small, int32_t radius, int32_t width, int32_t height, struct canvas *out) {
    struct canvas tmp = *small;
    tmp.px = malloc((size_t)small->width * (size_t)small->height * sizeof *tmp.px);
    out->px = malloc((size_t)width * (size_t)height * sizeof *out->px);
    if (tmp.px == NULL || out->px == NULL) {
        free(tmp.px);
        return -1;
    }
    for (int32_t i = 0; i < small->width * small->height; i++) {
        tmp.px[i] = small->px[i];
    }
    out->width = width, out->height = height, out->stride = width;
    (void)canvas_blur(&tmp, (struct canvas_rect){0, 0, tmp.width, tmp.height}, radius, 3);
    canvas_scale(out, (struct canvas_rect){0, 0, width, height}, &tmp, (struct canvas_rect){0, 0, tmp.width, tmp.height});
    free(tmp.px);
    return 0;
}

/* What a drawn wallpaper is made of: its ground, its fields of light and
 * shade, and how thick its specks are (0: none) over what share of it. */
struct drawing {
    struct theme_rgb top, foot;
    const struct field *fields;
    size_t count;
    uint32_t sparse;
    float share;
};

/* A drawing made small, then scaled up softly into the wallpaper and, more
 * blurred, into its copy for the glass; the specks go on the sharp one. */
static int draw_wallpaper(const struct drawing *d, int32_t width, int32_t height, struct canvas *wallpaper,
                          struct canvas *blurred) {
    struct canvas small = {.width = width / SMALL + 1, .height = height / SMALL + 1};
    int rc;
    small.stride = small.width;
    small.px = malloc((size_t)small.width * (size_t)small.height * sizeof *small.px);
    if (small.px == NULL) {
        return -1;
    }
    gradient(&small, d->top, d->foot);
    paint_fields(&small, d->fields, d->count);
    rc = scaled_up(&small, 2, width, height, wallpaper);
    rc = rc != 0 ? rc : scaled_up(&small, 8, width, height, blurred);
    if (rc == 0 && d->sparse != 0) {
        specks(wallpaper, d->sparse, d->share);
    }
    free(small.px);
    return rc;
}

int wallpaper_own(int32_t width, int32_t height, struct canvas *wallpaper, struct canvas *blurred) {
    const struct drawing own = {{222, 232, 240}, {180, 201, 219}, fields, sizeof fields / sizeof fields[0], 90, 1.0f};
    return draw_wallpaper(&own, width, height, wallpaper, blurred);
}

/* A live theme's picture: the light where the look puts it, a wider halo
 * round it, and the season's land as three hills along the foot, the far
 * ones paler. */
int wallpaper_live(const struct theme_look *look, int32_t width, int32_t height, struct canvas *wallpaper,
                   struct canvas *blurred) {
    struct theme_rgb g = look->glow, l = look->land, f = look->sky_foot;
    const struct field live[] = {
        {look->glow_x, look->glow_y, 0.34f, g.r, g.g, g.b, 70},
        {look->glow_x, look->glow_y, 0.13f, g.r, g.g, g.b, 220},
        {0.50f, 1.34f, 0.62f, (uint8_t)((l.r + f.r) / 2), (uint8_t)((l.g + f.g) / 2), (uint8_t)((l.b + f.b) / 2), 255},
        {0.12f, 1.22f, 0.50f, l.r, l.g, l.b, 255},
        {0.92f, 1.30f, 0.56f, (uint8_t)(l.r * 4 / 5), (uint8_t)(l.g * 4 / 5), (uint8_t)(l.b * 4 / 5), 255},
    };
    const struct drawing d = {look->sky_top, look->sky_foot, live, sizeof live / sizeof live[0],
                              look->stars > 0.05f ? (uint32_t)(700.0f / look->stars) : 0, 0.6f};
    return draw_wallpaper(&d, width, height, wallpaper, blurred);
}

struct canvas_rect wallpaper_cover(int32_t pw, int32_t ph, int32_t sw, int32_t sh) {
    int64_t w = pw, h = ph;
    if (pw <= 0 || ph <= 0 || sw <= 0 || sh <= 0) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    if ((int64_t)pw * sh > (int64_t)ph * sw) {
        w = (int64_t)ph * sw / sh; /* wider than the screen's shape: its sides go */
    } else {
        h = (int64_t)pw * sh / sw; /* higher: its top and foot go */
    }
    w = w < 1 ? 1 : w, h = h < 1 ? 1 : h;
    return (struct canvas_rect){(int32_t)((pw - w) / 2), (int32_t)((ph - h) / 2), (int32_t)w, (int32_t)h};
}

int wallpaper_from(const struct canvas *picture, struct canvas *wallpaper, struct canvas *blurred) {
    struct canvas_rect all = {0, 0, wallpaper->width, wallpaper->height};
    struct canvas small = {.width = wallpaper->width / SMALL + 1, .height = wallpaper->height / SMALL + 1};
    struct canvas_rect from = wallpaper_cover(picture->width, picture->height, all.w, all.h);
    small.stride = small.width;
    small.px = malloc((size_t)small.width * (size_t)small.height * sizeof *small.px);
    if (small.px == NULL || from.w == 0) {
        free(small.px);
        return -1;
    }
    canvas_scale(wallpaper, all, picture, from);
    canvas_scale(&small, (struct canvas_rect){0, 0, small.width, small.height}, picture, from);
    (void)canvas_blur(&small, (struct canvas_rect){0, 0, small.width, small.height}, 8, 3);
    canvas_scale(blurred, all, &small, (struct canvas_rect){0, 0, small.width, small.height});
    free(small.px);
    return 0;
}
