#include "desktop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "effects.h"

#define SMALL 8 /* the wallpaper is made at 1/SMALL of the screen */

struct field {
    float x, y, r; /* as shares of the small picture */
    uint8_t red, green, blue, alpha;
};

/* Soft colour fields over the gradient: the look of the mockup's backdrop. */
static const struct field fields[] = {
    {0.18f, 0.30f, 0.30f, 90, 60, 220, 150},  {0.80f, 0.25f, 0.28f, 230, 80, 160, 120},
    {0.55f, 0.80f, 0.35f, 40, 170, 220, 110}, {0.92f, 0.85f, 0.22f, 250, 170, 90, 90},
    {0.35f, 0.62f, 0.18f, 140, 90, 255, 100},
};

static void gradient(struct canvas *c) {
    for (int32_t y = 0; y < c->height; y++) {
        uint32_t t = (uint32_t)(y * 255 / (c->height > 1 ? c->height - 1 : 1));
        canvas_fill(c, (struct canvas_rect){0, y, c->width, 1},
                    canvas_rgba((uint8_t)(18 + t / 12), (uint8_t)(22 + t / 20), (uint8_t)(58 - t / 8), 255));
    }
}

static void paint_fields(struct canvas *c) {
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        const struct field *f = &fields[i];
        int32_t r = (int32_t)(f->r * (float)c->height), x = (int32_t)(f->x * (float)c->width) - r;
        int32_t y = (int32_t)(f->y * (float)c->height) - r;
        canvas_round_rect(c, (struct canvas_rect){x, y, 2 * r, 2 * r}, r,
                          canvas_rgba(f->red, f->green, f->blue, f->alpha));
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

int desktop_wallpaper(int32_t width, int32_t height, struct canvas *wallpaper, struct canvas *blurred) {
    struct canvas small = {.width = width / SMALL + 1, .height = height / SMALL + 1};
    int rc;
    small.stride = small.width;
    small.px = malloc((size_t)small.width * (size_t)small.height * sizeof *small.px);
    if (small.px == NULL) {
        return -1;
    }
    gradient(&small);
    paint_fields(&small);
    rc = scaled_up(&small, 2, width, height, wallpaper);
    rc = rc != 0 ? rc : scaled_up(&small, 8, width, height, blurred);
    free(small.px);
    return rc;
}

struct canvas_rect desktop_panel_at(int32_t width, int32_t height) {
    return (struct canvas_rect){DESKTOP_PANEL_MARGIN, height - DESKTOP_PANEL_HEIGHT - DESKTOP_PANEL_MARGIN,
                                width - 2 * DESKTOP_PANEL_MARGIN, DESKTOP_PANEL_HEIGHT};
}

/* Mica: the blurred wallpaper under the panel, frosted, a white sheen, rounded. */
static void panel_glass(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at) {
    struct canvas_rect all = {0, 0, panel->width, panel->height};
    canvas_fill(panel, all, 0);
    canvas_draw(panel, 0, 0, blurred, at, 255);
    canvas_frost(panel, all, 70, 50);
    canvas_fill_over(panel, (struct canvas_rect){0, 0, panel->width, 1}, canvas_rgba(255, 255, 255, 110));
    canvas_round_corners(panel, 16);
}

/* A dot of radius r at (x, y): the brush of the clock's hands. */
static void dot(struct canvas *c, float x, float y, int32_t r, canvas_color color) {
    canvas_round_rect(c, (struct canvas_rect){(int32_t)x - r, (int32_t)y - r, 2 * r, 2 * r}, r, color);
}

static void hand(struct canvas *c, float cx, float cy, float turns, int32_t length, canvas_color color) {
    for (int32_t i = 0; i < length; i++) {
        float d = (float)i;
        dot(c, cx + d * sinf(turns * 6.2831853f), cy - d * cosf(turns * 6.2831853f), 1, color);
    }
}

static void clock_dial(struct canvas *c, int32_t cx, int32_t cy, int32_t hour, int32_t minute) {
    canvas_round_rect(c, (struct canvas_rect){cx - 15, cy - 15, 30, 30}, 15, canvas_rgba(255, 255, 255, 150));
    hand(c, (float)cx, (float)cy, (float)(hour % 12) / 12.0f + (float)minute / 720.0f, 8, 0xff202838u);
    hand(c, (float)cx, (float)cy, (float)minute / 60.0f, 12, 0xff202838u);
    dot(c, (float)cx, (float)cy, 2, 0xff202838u);
}

/* Button i's box in the panel's own coordinates. */
static struct canvas_rect button_box(int32_t width, int32_t height, uint32_t buttons, uint32_t i) {
    return (struct canvas_rect){width / 2 - (int32_t)buttons * 26 + (int32_t)i * 52, height / 2 - 16, 44, 32};
}

int32_t desktop_panel_button_at(struct canvas_rect at, const struct panel_state *st, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < st->buttons && i < DESKTOP_PANEL_BUTTONS_MAX; i++) {
        struct canvas_rect b = button_box(at.w, at.h, st->buttons, i);
        if (x >= at.x + b.x && x < at.x + b.x + b.w && y >= at.y + b.y && y < at.y + b.y + b.h) {
            return (int32_t)i;
        }
    }
    return -1;
}

void desktop_panel(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at,
                   const struct panel_state *st) {
    int32_t mid = panel->height / 2;
    panel_glass(panel, blurred, at);
    canvas_round_rect(panel, (struct canvas_rect){12, mid - 15, 30, 30}, 15, canvas_rgba(255, 255, 255, 200));
    canvas_round_rect(panel, (struct canvas_rect){20, mid - 7, 14, 14}, 4, canvas_rgba(60, 90, 220, 255));
    for (uint32_t i = 0; i < st->buttons && i < DESKTOP_PANEL_BUTTONS_MAX; i++) {
        struct canvas_rect b = button_box(panel->width, panel->height, st->buttons, i);
        canvas_round_rect(panel, b, 10, canvas_rgba(255, 255, 255, i == st->active ? 170 : 70));
        canvas_round_rect(panel, (struct canvas_rect){b.x + 14, mid - 7, 16, 14}, 4, st->button[i]);
    }
    clock_dial(panel, panel->width - 34, mid, st->hour, st->minute);
    if (st->font != NULL) {
        char time[8];
        snprintf(time, sizeof time, "%02d:%02d", (int)(st->hour % 24), (int)(st->minute % 60));
        canvas_text(panel, st->font, panel->width - 60 - canvas_text_width(st->font, 18.0f, time), mid + 6, 18.0f, time,
                    0xf0182030u);
    }
}
