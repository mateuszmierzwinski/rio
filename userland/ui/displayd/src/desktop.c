#include "desktop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"
#include "launch.h"

#define SMALL 8 /* the wallpaper is made at 1/SMALL of the screen */
#define INK 0xff1d2633u
#define GREY 0xff667280u
#define ROW_H 35       /* a task's plate and the gap under it */
#define TASKS_TOP 150
#define TASK_ICON 21   /* two thirds of the 32 it was (Matt, 2026-12-23) */
#define PAD 12
#define PANEL_NARROWEST 154 /* two thirds of the 230 it was */
#define CLOCK_PX 44.0f
#define METERS_Y 90
#define METER_GAP 8    /* clear between two meters */
#define MENU_TAB_ROUND 16
#define CLOSE_MARK_ROOM 22 /* a task plate's right end: its close mark */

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

struct canvas_rect desktop_cover(int32_t pw, int32_t ph, int32_t sw, int32_t sh) {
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

int desktop_wallpaper_from(const struct canvas *picture, struct canvas *wallpaper, struct canvas *blurred) {
    struct canvas_rect all = {0, 0, wallpaper->width, wallpaper->height};
    struct canvas small = {.width = wallpaper->width / SMALL + 1, .height = wallpaper->height / SMALL + 1};
    struct canvas_rect from = desktop_cover(picture->width, picture->height, all.w, all.h);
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

/* Words cut to `room` pixels, ".." in place of what did not fit (never
 * inside a UTF-8 character). */
static void say_fitted(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *text,
                       int32_t room, canvas_color color) {
    char cut[64];
    size_t n = strlen(text) < sizeof cut - 3u ? strlen(text) : sizeof cut - 3u;
    memcpy(cut, text, n), cut[n] = '\0';
    while (n > 1 && say_width(f, px, cut) > room) {
        n--;
        while (n > 1 && ((uint8_t)cut[n] & 0xc0u) == 0x80u) {
            n--;
        }
        memcpy(cut + n, "..", 3);
    }
    say(c, f, x, y, px, cut, color);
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

/* The Menu's tab: a bubble out of the screen's top left corner, on the
 * wallpaper like the icons; the menu unfolds under it, to the right. */
void desktop_menu_tab(struct canvas *wallpaper, const struct canvas_font *font) {
    struct canvas_rect b = desktop_menu_tab_at();
    canvas_round_rect(wallpaper, (struct canvas_rect){-MENU_TAB_ROUND, -MENU_TAB_ROUND, b.w + MENU_TAB_ROUND, b.h + MENU_TAB_ROUND},
                      MENU_TAB_ROUND, canvas_rgba(255, 255, 255, 215));
    for (int32_t i = 0; i < 3; i++) {
        canvas_fill(wallpaper, (struct canvas_rect){14, 10 + i * 5, 14, 2}, INK);
    }
    say(wallpaper, font, 36, 21, 15.0f, "Menu", INK);
}

struct canvas_rect desktop_menu_tab_at(void) {
    return (struct canvas_rect){0, 0, 88, 32};
}

bool desktop_on_menu_button(int32_t x, int32_t y) {
    struct canvas_rect b = desktop_menu_tab_at();
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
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
    int32_t w = width * 200 / 1920, margin = width * 24 / 1920;
    w = w < PANEL_NARROWEST ? PANEL_NARROWEST : w;
    return (struct canvas_rect){width - w - margin, margin, w, height - 2 * margin};
}

static struct canvas_rect row_box(int32_t width, uint32_t i) {
    return (struct canvas_rect){6, TASKS_TOP + (int32_t)i * ROW_H, width - 12, ROW_H - 3};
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

uint32_t desktop_panel_close_at(struct canvas_rect at, const struct panel_state *st, int32_t x, int32_t y) {
    return x >= at.x + at.w - 6 - CLOSE_MARK_ROOM ? desktop_panel_window_at(at, st, x, y) : 0;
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

/* The time and, under it, the date in smaller letters: both centred. */
static void clock_and_date(struct canvas *c, const struct panel_state *st) {
    char time[8];
    const char *half = "";
    int hour = (int)(st->hour % 24), minute = (int)(st->minute % 60);
    if (st->clock12) {
        snprintf(time, sizeof time, "%d:%02d", hour % 12 == 0 ? 12 : hour % 12, minute);
        half = hour < 12 ? "AM" : "PM";
    } else {
        snprintf(time, sizeof time, "%02d:%02d", hour, minute);
    }
    int32_t w = say_width(st->font, CLOCK_PX, time), tail = half[0] != '\0' ? say_width(st->font, 15.0f, half) + 5 : 0;
    int32_t x = (c->width - w - tail) / 2;
    say(c, st->font, x, 50, CLOCK_PX, time, INK);
    say(c, st->font, x + w + 5, 50, 15.0f, half, GREY);
    say(c, st->font, (c->width - say_width(st->font, 14.0f, st->date)) / 2, 72, 14.0f, st->date, GREY);
}

#define STATUS_INK 0xff3a4552u
#define STATUS_DIM 0xffa9b3bdu /* an icon whose thing is not there */
#define STATUS_FOOT 22         /* the icons' top, from the panel's foot */
#define STATUS_SOUND_X 22      /* the sound icon, from the network icon */
#define TIP_PX 13.0f
#define TIP_PAD 9

/* Wired network (a plug's two prongs on a body) and sound (a speaker and a
 * wave), small, at the panel's foot: what the board has, each dimmed when it
 * is not there (no address; no sound server). */
static void status_icons(struct canvas *c, const struct panel_state *st, int32_t y) {
    const canvas_color net = st->net_up ? STATUS_INK : STATUS_DIM, sound = st->sound_on ? STATUS_INK : STATUS_DIM;
    const float cone[6] = {(float)PAD + 25, (float)y + 5, (float)PAD + 30, (float)y, (float)PAD + 30, (float)y + 10};
    canvas_round_rect(c, (struct canvas_rect){PAD, y + 2, 9, 6}, 2, net);
    canvas_fill(c, (struct canvas_rect){PAD + 2, y, 1, 3}, net);
    canvas_fill(c, (struct canvas_rect){PAD + 6, y, 1, 3}, net);
    canvas_fill(c, (struct canvas_rect){PAD + 4, y + 8, 1, 3}, net);
    canvas_fill(c, (struct canvas_rect){PAD + STATUS_SOUND_X, y + 3, 4, 4}, sound);
    canvas_triangle(c, cone, sound);
    canvas_fill(c, (struct canvas_rect){PAD + 32, y + 3, 1, 4}, sound);
    canvas_fill(c, (struct canvas_rect){PAD + 34, y + 1, 1, 8}, sound);
}

enum panel_status desktop_panel_status_at(struct canvas_rect at, int32_t x, int32_t y) {
    int32_t px = x - at.x - PAD, py = y - (at.y + at.h - STATUS_FOOT);
    if (py < -6 || py >= 17 || px < -5 || px >= STATUS_SOUND_X + 18) {
        return PANEL_STATUS_NONE;
    }
    return px < STATUS_SOUND_X - 4 ? PANEL_STATUS_NETWORK : PANEL_STATUS_SOUND;
}

int32_t desktop_tip_text_width(const struct canvas_font *font, const char *text) {
    return say_width(font, TIP_PX, text);
}

struct canvas_rect desktop_tip_place(struct canvas_rect at, enum panel_status which, int32_t text_width,
                                     int32_t screen_width) {
    int32_t w = text_width + 2 * TIP_PAD, h = 28, x = at.x - w - 8;
    (void)which; /* both icons' tips stand in one place: beside the panel's foot */
    x = x + w > screen_width - 6 ? screen_width - 6 - w : x;
    return (struct canvas_rect){x < 6 ? 6 : x, at.y + at.h - STATUS_FOOT - 9, w, h};
}

void desktop_tip_draw(struct canvas *surface, const struct canvas_font *font, const char *text) {
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, canvas_rgba(255, 255, 255, 225));
    say(surface, font, TIP_PAD, 19, TIP_PX, text, INK);
}

/* One meter: its bars and its name under them, `room` wide with a clear gap
 * kept to the next one, so four read as four. */
static void meter(struct canvas *c, const struct canvas_font *f, const struct panel_meter *m, int32_t x, int32_t room) {
    int32_t pitch = (room - METER_GAP) / (int32_t)PANEL_METER_BARS;
    for (uint32_t i = 0; i < PANEL_METER_BARS; i++) {
        int32_t h = 2 + m->bar[i] * 26 / 100;
        canvas_fill(c, (struct canvas_rect){x + (int32_t)i * pitch, METERS_Y + 28 - h, pitch - 1, h},
                    i + 1u == PANEL_METER_BARS ? 0xff2f7fd0u : 0xff7fa9cfu);
    }
    say(c, f, x, METERS_Y + 42, 11.0f, m->label, GREY);
}

static void mark(struct canvas *c, uint8_t which, int32_t x, int32_t mid) {
    if (which == PANEL_MARK_DOT) { /* a running window: its close mark, a small x */
        for (int32_t i = 0; i < 7; i++) {
            canvas_fill(c, (struct canvas_rect){x - 3 + i, mid - 3 + i, 2, 1}, 0xff3a4552u);
            canvas_fill(c, (struct canvas_rect){x - 3 + i, mid + 3 - i, 2, 1}, 0xff3a4552u);
        }
    } else if (which == PANEL_MARK_PAUSE) {
        canvas_fill(c, (struct canvas_rect){x - 2, mid - 6, 3, 12}, 0xff3a4552u);
        canvas_fill(c, (struct canvas_rect){x + 4, mid - 6, 3, 12}, 0xff3a4552u);
    }
}

static void task_row(struct canvas *c, const struct panel_state *st, uint32_t i) {
    const struct panel_task *t = &st->task[i];
    struct canvas_rect b = row_box(c->width, i);
    if (i == st->active) {
        canvas_round_rect(c, b, 8, canvas_rgba(255, 255, 255, 170));
    }
    icon_draw(c, t->icon, b.x + 5, b.y + (b.h - TASK_ICON) / 2, TASK_ICON);
    int32_t room = b.w - TASK_ICON - 11 - CLOSE_MARK_ROOM;
    say_fitted(c, st->font, b.x + TASK_ICON + 11, b.y + (t->note != NULL ? 14 : 20), 13.0f, t->name, room, INK);
    if (t->note != NULL) {
        say_fitted(c, st->font, b.x + TASK_ICON + 11, b.y + 26, 10.0f, t->note, room, GREY);
    }
    mark(c, t->mark, b.x + b.w - 12, b.y + b.h / 2);
}

void desktop_panel(struct canvas *panel, const struct canvas *blurred, struct canvas_rect at,
                   const struct panel_state *st) {
    int32_t step = (panel->width - 2 * PAD + METER_GAP) / (int32_t)PANEL_METERS;
    panel_glass(panel, blurred, at);
    clock_and_date(panel, st);
    for (uint32_t i = 0; i < PANEL_METERS; i++) {
        meter(panel, st->font, &st->meter[i], PAD + (int32_t)i * step, step);
    }
    for (uint32_t i = 0; i < st->tasks && i < PANEL_TASKS_MAX; i++) {
        task_row(panel, st, i);
    }
    status_icons(panel, st, panel->height - STATUS_FOOT);
}
