#include "desktop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "effects.h"
#include "launch.h"

#define SMALL 8 /* the wallpaper is made at 1/SMALL of the screen */
#define INK 0xff1d2633u
#define GREY 0xff667280u
#define ROW_H 56
#define TASKS_TOP 330
#define PAD 20

/* ── the wallpaper ────────────────────────────────────────────────────────── */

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

static void gradient(struct canvas *c) {
    for (int32_t y = 0; y < c->height; y++) {
        uint32_t t = (uint32_t)(y * 255 / (c->height > 1 ? c->height - 1 : 1));
        canvas_fill(c, (struct canvas_rect){0, y, c->width, 1},
                    canvas_rgba((uint8_t)(222 - t / 6), (uint8_t)(232 - t / 8), (uint8_t)(240 - t / 12), 255));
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

/* Frost: fine white specks at full size, from a fixed seed (the same picture
 * every start). */
static void frost(struct canvas *c) {
    uint32_t seed = 0x9e3779b9u, n = (uint32_t)(c->width * c->height / 90);
    for (uint32_t i = 0; i < n; i++) {
        seed = seed * 1664525u + 1013904223u;
        int32_t x = (int32_t)((seed >> 8) % (uint32_t)c->width);
        seed = seed * 1664525u + 1013904223u;
        int32_t y = (int32_t)((seed >> 8) % (uint32_t)c->height);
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
    if (rc == 0) {
        frost(wallpaper);
    }
    free(small.px);
    return rc;
}

/* ── the desktop's icons ──────────────────────────────────────────────────── */

static void say(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *text,
                canvas_color color) {
    if (f != NULL) {
        canvas_text(c, f, x, y, px, text, color);
    }
}

static int32_t say_width(const struct canvas_font *f, float px, const char *text) {
    return f != NULL ? canvas_text_width(f, px, text) : 0;
}

/* Words centred on x, with a soft light halo so they read on any wallpaper. */
static void label(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, const char *text) {
    int32_t w = f != NULL ? canvas_text_width(f, 15.0f, text) : 0;
    canvas_round_rect(c, (struct canvas_rect){x - w / 2 - 6, y - 15, w + 12, 21}, 8, canvas_rgba(255, 255, 255, 110));
    say(c, f, x - w / 2, y, 15.0f, text, INK);
}

void desktop_icons(struct canvas *wallpaper, const struct canvas_font *font) {
    uint32_t n = 0;
    const struct launch_entry *e = launch_desktop(&n);
    int32_t size = wallpaper->height * 64 / 1080;
    for (uint32_t i = 0; i < n; i++) {
        struct canvas_rect b = launch_icon_box(wallpaper->height, i);
        icon_draw(wallpaper, e[i].icon, 70 - size / 2, b.y, size);
        label(wallpaper, font, 70, b.y + size + 22, e[i].label);
    }
}

bool desktop_on_menu_button(struct canvas_rect at, int32_t x, int32_t y) {
    return x >= at.x + PAD - 6 && x < at.x + at.w - PAD + 6 && y >= at.y + 236 && y < at.y + 236 + 38;
}

/* ── the panel ────────────────────────────────────────────────────────────── */

void panel_add_task(struct panel_state *st, uint32_t window, enum icon icon, const char *name, const char *note,
                    uint8_t mark, uint32_t top) {
    if (st->tasks >= PANEL_TASKS_MAX) {
        return;
    }
    st->task[st->tasks] = (struct panel_task){.window = window, .icon = icon, .name = name, .note = note, .mark = mark};
    st->active = window == top && window != 0 ? st->tasks : st->active;
    st->tasks++;
}

struct canvas_rect desktop_panel_at(int32_t width, int32_t height) {
    int32_t w = width * 300 / 1920, margin = width * 24 / 1920;
    w = w < 230 ? 230 : w;
    return (struct canvas_rect){width - w - margin, margin, w, height - 2 * margin};
}

static struct canvas_rect row_box(int32_t width, uint32_t i) {
    return (struct canvas_rect){10, TASKS_TOP + (int32_t)i * ROW_H, width - 20, ROW_H - 6};
}

uint32_t desktop_panel_window_at(struct canvas_rect at, const struct panel_state *st, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < st->tasks && i < PANEL_TASKS_MAX; i++) {
        struct canvas_rect b = row_box(at.w, i);
        if (x >= at.x + b.x && x < at.x + b.x + b.w && y >= at.y + b.y && y < at.y + b.y + b.h) {
            return st->task[i].window;
        }
    }
    return 0;
}

/* Light glass: the blurred wallpaper under the panel, frosted nearly white,
 * a hairline round it, rounded. */
static void panel_glass(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at) {
    struct canvas_rect all = {0, 0, panel->width, panel->height};
    canvas_fill(panel, all, 0);
    canvas_draw(panel, 0, 0, blurred, at, 255);
    canvas_frost(panel, all, 170, 40);
    canvas_fill_over(panel, (struct canvas_rect){0, 0, panel->width, 1}, canvas_rgba(255, 255, 255, 230));
    canvas_fill_over(panel, (struct canvas_rect){0, 0, 1, panel->height}, canvas_rgba(120, 135, 150, 60));
    canvas_round_corners(panel, 18);
}

static void clock_and_date(struct canvas *c, const struct panel_state *st) {
    char time[8];
    int hour = (int)(st->hour % 24), minute = (int)(st->minute % 60);
    if (st->clock12) {
        snprintf(time, sizeof time, "%d:%02d", hour % 12 == 0 ? 12 : hour % 12, minute);
        say(c, st->font, say_width(st->font, 50.0f, time) + PAD + 8, 70, 22.0f, hour < 12 ? "AM" : "PM", GREY);
    } else {
        snprintf(time, sizeof time, "%02d:%02d", hour, minute);
    }
    say(c, st->font, PAD, 70, 50.0f, time, INK);
    say(c, st->font, PAD, 102, 19.0f, st->date, GREY);
}

/* Wired network (a plug's two prongs on a body) and sound (a speaker and a
 * wave): what the board has. */
static void status_icons(struct canvas *c, int32_t y) {
    canvas_round_rect(c, (struct canvas_rect){PAD, y + 4, 18, 12}, 3, 0xff3a4552u);
    canvas_fill(c, (struct canvas_rect){PAD + 4, y, 3, 5}, 0xff3a4552u);
    canvas_fill(c, (struct canvas_rect){PAD + 11, y, 3, 5}, 0xff3a4552u);
    canvas_fill(c, (struct canvas_rect){PAD + 8, y + 16, 2, 5}, 0xff3a4552u);
    const float cone[6] = {(float)PAD + 50, (float)y + 10, (float)PAD + 60, (float)y + 1, (float)PAD + 60,
                           (float)y + 19};
    canvas_fill(c, (struct canvas_rect){PAD + 44, y + 6, 7, 8}, 0xff3a4552u);
    canvas_triangle(c, cone, 0xff3a4552u);
    canvas_fill(c, (struct canvas_rect){PAD + 64, y + 6, 2, 8}, 0xff3a4552u);
    canvas_fill(c, (struct canvas_rect){PAD + 68, y + 3, 2, 14}, 0xff3a4552u);
}

static void meter(struct canvas *c, const struct canvas_font *f, const struct panel_meter *m, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < PANEL_METER_BARS; i++) {
        int32_t h = 2 + m->bar[i] * 30 / 100;
        canvas_fill(c, (struct canvas_rect){x + (int32_t)i * 6, y + 32 - h, 4, h},
                    i + 1u == PANEL_METER_BARS ? 0xff2f7fd0u : 0xff7fa9cfu);
    }
    say(c, f, x + 4, y + 52, 13.0f, m->label, GREY);
}

static void menu_button(struct canvas *c, const struct canvas_font *f, int32_t y) {
    struct canvas_rect b = {PAD - 6, y, c->width - 2 * PAD + 12, 38};
    canvas_round_rect(c, b, 10, canvas_rgba(255, 255, 255, 220));
    for (int32_t i = 0; i < 3; i++) {
        canvas_fill(c, (struct canvas_rect){b.x + b.w / 2 - 44, y + 12 + i * 6, 16, 2}, INK);
    }
    say(c, f, b.x + b.w / 2 - 18, y + 25, 17.0f, "Menu", INK);
}

static void mark(struct canvas *c, uint8_t which, int32_t x, int32_t mid) {
    if (which == PANEL_MARK_DOT) {
        canvas_round_rect(c, (struct canvas_rect){x, mid - 3, 6, 6}, 3, 0xff3a4552u);
    } else if (which == PANEL_MARK_PAUSE) {
        canvas_fill(c, (struct canvas_rect){x - 2, mid - 6, 3, 12}, 0xff3a4552u);
        canvas_fill(c, (struct canvas_rect){x + 4, mid - 6, 3, 12}, 0xff3a4552u);
    }
}

static void task_row(struct canvas *c, const struct panel_state *st, uint32_t i) {
    const struct panel_task *t = &st->task[i];
    struct canvas_rect b = row_box(c->width, i);
    if (i == st->active) {
        canvas_round_rect(c, b, 10, canvas_rgba(255, 255, 255, 170));
    }
    icon_draw(c, t->icon, b.x + 8, b.y + 9, 32);
    say(c, st->font, b.x + 52, b.y + (t->note != NULL ? 22 : 31), 16.0f, t->name, INK);
    if (t->note != NULL) {
        say(c, st->font, b.x + 52, b.y + 41, 13.0f, t->note, GREY);
    }
    mark(c, t->mark, b.x + b.w - 18, b.y + b.h / 2);
}

void desktop_panel(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at,
                   const struct panel_state *st) {
    int32_t step = (panel->width - 2 * PAD) / (int32_t)PANEL_METERS;
    panel_glass(panel, blurred, at);
    clock_and_date(panel, st);
    status_icons(panel, 128);
    for (uint32_t i = 0; i < PANEL_METERS; i++) {
        meter(panel, st->font, &st->meter[i], PAD + (int32_t)i * step, 166);
    }
    menu_button(panel, st->font, 236);
    canvas_fill_over(panel, (struct canvas_rect){PAD, 292, panel->width - 2 * PAD, 1}, 0x3013171bu /* a hairline, premultiplied */);
    say(panel, st->font, PAD, 316, 12.0f, "TASKBAR", GREY);
    for (uint32_t i = 0; i < st->tasks && i < PANEL_TASKS_MAX; i++) {
        task_row(panel, st, i);
    }
}
