#include "demo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "chrome.h"
#include "effects.h"
#include "icons.h"

#define BARS 40
#define RAISE_EVERY 4.0
#define INK 0xff1d2633u
#define GREY 0xff6b7683u
#define LINE 0x3013171bu /* a hairline: (100, 120, 144) at 0x30, premultiplied */
#define FIELD 0xfff7f9fbu
#define ACCENT 0xff2f7fd0u

/* Where each window is on a 1920 x 1080 screen (scaled to the real one), its
 * icon and title: the concept's four. */
static const struct canvas_rect places[DEMO_WINDOWS] = {
    {250, 110, 710, 480}, {1020, 260, 460, 330}, {460, 660, 500, 320}, {1020, 660, 390, 320}};
static const enum icon icons[DEMO_WINDOWS] = {ICON_TRACKER, ICON_MEDIA, ICON_TERMINAL, ICON_PREFERENCES};
static const char *const titles[DEMO_WINDOWS] = {"Files: /home/Documents", "Media", "Terminal: sh", "Preferences"};

static void say(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *text,
                canvas_color color) {
    if (f != NULL) {
        canvas_text(c, f, x, y, px, text, color);
    }
}

static void hairline(struct canvas *c, struct canvas_rect r) {
    canvas_fill_over(c, r, LINE);
}

/* ── Files ────────────────────────────────────────────────────────────────── */

static void files_toolbar(struct canvas *c, const struct canvas_font *f, struct canvas_rect a) {
    canvas_round_rect(c, (struct canvas_rect){a.x, a.y, 52, 28}, 6, FIELD);
    say(c, f, a.x + 12, a.y + 19, 14.0f, "<  >", GREY);
    canvas_round_rect(c, (struct canvas_rect){a.x + 62, a.y, a.w - 300, 28}, 6, FIELD);
    icon_draw(c, ICON_FOLDER, a.x + 70, a.y + 5, 18);
    say(c, f, a.x + 96, a.y + 19, 14.0f, "/home  >  Documents", INK);
    canvas_round_rect(c, (struct canvas_rect){a.x + a.w - 228, a.y, 228, 28}, 6, FIELD);
    say(c, f, a.x + a.w - 210, a.y + 19, 14.0f, "Search", GREY);
}

static void files_sidebar(struct canvas *c, const struct canvas_font *f, struct canvas_rect a) {
    static const char *const places_[] = {"Desktop", "Documents", "Downloads", "Media", "Projects", "System"};
    static const enum icon marks[] = {ICON_HOME, ICON_FOLDER, ICON_FOLDER, ICON_MEDIA, ICON_FOLDER, ICON_FOLDER};
    say(c, f, a.x + 10, a.y + 18, 13.0f, "Favorites", GREY);
    for (int32_t i = 0; i < 6; i++) {
        int32_t y = a.y + 30 + i * 28;
        if (i == 1) {
            canvas_round_rect(c, (struct canvas_rect){a.x + 4, y, a.w - 8, 26}, 6, 0x30091827u /* the accent at 0x30, premultiplied */);
        }
        icon_draw(c, marks[i], a.x + 12, y + 4, 18);
        say(c, f, a.x + 38, y + 18, 14.0f, places_[i], INK);
    }
    hairline(c, (struct canvas_rect){a.x + a.w, a.y, 1, a.h});
}

static void files_grid(struct canvas *c, const struct canvas_font *f, struct canvas_rect a) {
    static const char *const names[] = {"Applications", "Demos", "Develop", "Media", "Projects", "System"};
    static const enum icon marks[] = {ICON_FOLDER, ICON_FOLDER, ICON_FOLDER, ICON_MEDIA, ICON_FOLDER, ICON_PREFERENCES};
    for (int32_t i = 0; i < 6; i++) {
        int32_t x = a.x + 20 + (i % 4) * 120, y = a.y + 16 + (i / 4) * 120;
        int32_t w = f != NULL ? canvas_text_width(f, 14.0f, names[i]) : 0;
        icon_draw(c, marks[i], x + 22, y, 64);
        say(c, f, x + 54 - w / 2, y + 84, 14.0f, names[i], INK);
    }
}

static void files(struct canvas *c, const struct canvas_font *f) {
    struct canvas_rect a = chrome_content(c);
    int32_t side = 170, top = a.y + 40;
    files_toolbar(c, f, (struct canvas_rect){a.x + 6, a.y + 2, a.w - 12, 28});
    hairline(c, (struct canvas_rect){a.x, top - 4, a.w, 1});
    files_sidebar(c, f, (struct canvas_rect){a.x, top, side, a.h - 70});
    files_grid(c, f, (struct canvas_rect){a.x + side, top, a.w - side, a.h - 70});
    hairline(c, (struct canvas_rect){a.x, a.y + a.h - 26, a.w, 1});
    say(c, f, a.x + 10, a.y + a.h - 8, 13.0f, "6 items   |   XFS on ROOT", GREY);
}

/* ── Media ────────────────────────────────────────────────────────────────── */

static struct canvas_rect wave_area(const struct canvas *c) {
    struct canvas_rect a = chrome_content(c);
    return (struct canvas_rect){a.x + 6, a.y + 4, a.w - 12, 120};
}

static void wave(struct canvas *c, double t) {
    struct canvas_rect a = wave_area(c);
    int32_t step = (a.w - 16) / BARS;
    canvas_round_rect(c, a, 10, 0xffffffffu);
    canvas_round_rect(c, (struct canvas_rect){a.x + 1, a.y + 1, a.w - 2, a.h - 2}, 9, 0xfff4f7fau);
    for (int32_t i = 0; i < BARS; i++) {
        double level = 0.15 + 0.8 * fabs(sin(t * (0.9 + 0.07 * i) + i * 0.7) * sin(t * 0.37 + i * 0.21));
        int32_t h = (int32_t)(level * (a.h - 24));
        canvas_fill(c, (struct canvas_rect){a.x + 8 + i * step + 1, a.y + a.h - 12 - h, step - 3, h}, 0xff4a78a8u);
    }
}

static void transport(struct canvas *c, struct canvas_rect a) {
    int32_t mid = a.y + a.h / 2, x = a.x + a.w / 2;
    const float back[6] = {(float)x - 50, (float)mid, (float)x - 36, (float)mid - 9, (float)x - 36, (float)mid + 9};
    const float next[6] = {(float)x + 50, (float)mid, (float)x + 36, (float)mid - 9, (float)x + 36, (float)mid + 9};
    canvas_triangle(c, back, 0xff3a4552u);
    canvas_triangle(c, next, 0xff3a4552u);
    canvas_fill(c, (struct canvas_rect){x - 9, mid - 11, 6, 22}, 0xff3a4552u); /* pause */
    canvas_fill(c, (struct canvas_rect){x + 3, mid - 11, 6, 22}, 0xff3a4552u);
}

static void media_still(struct canvas *c, const struct canvas_font *f) {
    struct canvas_rect a = chrome_content(c);
    int32_t y = a.y + 136;
    say(c, f, a.x + 8, y + 14, 15.0f, "chord.flac  -  48 kHz", INK);
    say(c, f, a.x + 8, y + 42, 12.0f, "0:38", GREY);
    canvas_round_rect(c, (struct canvas_rect){a.x + 48, y + 34, a.w - 110, 6}, 3, 0xffd5dce4u);
    canvas_round_rect(c, (struct canvas_rect){a.x + 48, y + 34, (a.w - 110) * 3 / 5, 6}, 3, ACCENT);
    say(c, f, a.x + a.w - 50, y + 42, 12.0f, "-0:28", GREY);
    canvas_round_rect(c, (struct canvas_rect){a.x + 8, y + 58, 54, 54}, 8, 0xff2c3e66u);
    canvas_round_rect(c, (struct canvas_rect){a.x + 20, y + 70, 30, 30}, 15, 0xff8fb4e8u);
    transport(c, (struct canvas_rect){a.x, y + 58, a.w, 54});
}

/* ── Terminal and Preferences ─────────────────────────────────────────────── */

/* The terminal's lines, the display's own size among them. */
static void terminal(struct canvas *c, const struct canvas_font *f, int32_t width, int32_t height) {
    char display[48];
    const char *lines[] = {"QuokkaOS on minikern", "riscv64, 4 harts at 1.5 GHz", "memory: 8 GiB", display, "", "$"};
    struct canvas_rect a = chrome_content(c);
    snprintf(display, sizeof display, "display: %dx%d at 60 Hz", (int)width, (int)height);
    canvas_round_rect(c, a, 8, 0xfffbfcfdu);
    for (int32_t i = 0; i < 6; i++) {
        say(c, f, a.x + 14, a.y + 26 + i * 22, 14.0f, lines[i], 0xff27313cu);
    }
}

static void toggle(struct canvas *c, int32_t x, int32_t y, bool on) {
    canvas_round_rect(c, (struct canvas_rect){x, y, 40, 22}, 11, on ? 0xff2f6f8fu : 0xffc8d0d8u);
    canvas_round_rect(c, (struct canvas_rect){on ? x + 20 : x + 2, y + 2, 18, 18}, 9, 0xffffffffu);
}

static void slider(struct canvas *c, struct canvas_rect a, int32_t share_of_100) {
    canvas_round_rect(c, (struct canvas_rect){a.x, a.y, a.w, 4}, 2, 0xffd5dce4u);
    canvas_round_rect(c, (struct canvas_rect){a.x, a.y, a.w * share_of_100 / 100, 4}, 2, 0xff2f6f8fu);
    canvas_round_rect(c, (struct canvas_rect){a.x + a.w * share_of_100 / 100 - 8, a.y - 6, 16, 16}, 8, 0xff2f6f8fu);
}

static void layouts(struct canvas *c, int32_t x, int32_t y) {
    for (int32_t i = 0; i < 4; i++) {
        struct canvas_rect r = {x + i * 52, y, 44, 32};
        canvas_round_rect(c, r, 5, i == 0 ? 0xff2f6f8fu : 0xffaab6c2u);
        canvas_round_rect(c, (struct canvas_rect){r.x + 2, r.y + 2, r.w - 4, r.h - 4}, 4, 0xfff2f5f8u);
        canvas_fill(c, (struct canvas_rect){r.x + 6, r.y + 6, 14, r.h - 12}, i == 0 ? 0xff2f6f8fu : 0xff8d9aa8u);
        canvas_fill(c, (struct canvas_rect){r.x + 23, r.y + 6, 15, (r.h - 15) / 2}, 0xffb5c0cbu);
        canvas_fill(c, (struct canvas_rect){r.x + 23, r.y + 6 + (r.h - 9) / 2, 15, (r.h - 15) / 2}, 0xffb5c0cbu);
    }
}

static void preferences(struct canvas *c, const struct canvas_font *f) {
    struct canvas_rect a = chrome_content(c);
    say(c, f, a.x + 8, a.y + 22, 15.0f, "Workspace layouts", INK);
    layouts(c, a.x + 8, a.y + 34);
    toggle(c, a.x + a.w - 52, a.y + 39, true);
    hairline(c, (struct canvas_rect){a.x + 8, a.y + 80, a.w - 16, 1});
    say(c, f, a.x + 8, a.y + 106, 15.0f, "Sound", INK);
    slider(c, (struct canvas_rect){a.x + 10, a.y + 124, a.w - 90, 4}, 50);
    toggle(c, a.x + a.w - 52, a.y + 114, true);
    hairline(c, (struct canvas_rect){a.x + 8, a.y + 152, a.w - 16, 1});
    say(c, f, a.x + 8, a.y + 178, 15.0f, "Glass blur", INK);
    slider(c, (struct canvas_rect){a.x + 10, a.y + 200, a.w - 30, 4}, 70);
}

/* ── the demo ─────────────────────────────────────────────────────────────── */

/* Where window i goes on a screen `width` x `height`: the 1920-wide layout's
 * places scaled, each window kept whole on the screen and clear of the
 * panel (on a smaller screen they overlap, as windows do). */
static struct canvas_rect place_on(int32_t width, int32_t height, uint32_t i) {
    struct canvas_rect r = places[i], panel = desktop_panel_at(width, height);
    int32_t x = r.x * width / 1920, y = r.y * width / 1920, right = panel.x - 16;
    x = x + r.w > right ? right - r.w : x;
    y = y + r.h > height - 16 ? height - 16 - r.h : y;
    return (struct canvas_rect){x < 140 ? 140 : x, y < 16 ? 16 : y, r.w, r.h}; /* 140: right of the desktop's icons */
}

static void fill_in(struct demo *d, struct scene *s) {
    files(scene_surface(s, d->id[0]), d->font);
    media_still(scene_surface(s, d->id[1]), d->font);
    terminal(scene_surface(s, d->id[2]), d->font, s->back.width, s->back.height);
    preferences(scene_surface(s, d->id[3]), d->font);
    wave(scene_surface(s, d->id[1]), 0.0);
}

int demo_open(struct demo *d, struct scene *s, const struct canvas_font *font) {
    for (uint32_t i = 0; i < DEMO_WINDOWS; i++) {
        d->id[i] = scene_open(s, place_on(s->back.width, s->back.height, i));
        if (d->id[i] == 0) {
            return -1;
        }
        chrome_dress(s, d->id[i], icons[i], font, titles[i]);
        d->typed[i][0] = '\0';
    }
    d->font = font;
    fill_in(d, s);
    d->top = DEMO_WINDOWS - 1u;
    d->home_x = place_on(s->back.width, s->back.height, 0).x, d->home_y = place_on(s->back.width, s->back.height, 0).y;
    return 0;
}

bool demo_step(struct demo *d, struct scene *s, double t, bool autopilot) {
    struct canvas *m = scene_surface(s, d->id[1]);
    wave(m, t);
    scene_window_changed(s, d->id[1], wave_area(m));
    if (!autopilot) {
        return false;
    }
    scene_move(s, d->id[0], d->home_x + (int32_t)(60.0 * sin(t * 0.5)), d->home_y + (int32_t)(20.0 * sin(t * 1.0)));
    if (t - d->raised_at < RAISE_EVERY) {
        return false;
    }
    d->raised_at = t;
    d->top = (d->top + 1u) % DEMO_WINDOWS;
    scene_raise(s, d->id[d->top]);
    return true;
}

void demo_tasks(const struct demo *d, const struct scene *s, struct panel_state *st) {
    static const char *const names[DEMO_WINDOWS] = {"Files", "Media", "Terminal", "Preferences"};
    static const char *const notes[DEMO_WINDOWS] = {"Documents (/home)", "chord.flac", "sh", "System settings"};
    static const uint8_t marks[DEMO_WINDOWS] = {PANEL_MARK_DOT, PANEL_MARK_PAUSE, PANEL_MARK_DOT, PANEL_MARK_DOT};
    uint32_t top = s->windows != 0 ? s->window[s->order[s->windows - 1u]].id : 0u;
    for (uint32_t i = 0; i < DEMO_WINDOWS; i++) {
        panel_add_task(st, d->id[i], icons[i], names[i], notes[i], marks[i], top);
    }
}

#define KEY_BACKSPACE 0xff08u
#define TYPED_PX 14.0f

/* Where what was typed shows: the terminal's prompt line. */
static struct canvas_rect typed_strip(const struct canvas *surface) {
    struct canvas_rect c = chrome_content(surface);
    return (struct canvas_rect){c.x + 30, c.y + 26 + 5 * 22 - 16, c.w - 44, 22};
}

static void show_typed(struct demo *d, struct scene *s, uint32_t i) {
    struct canvas *surface = scene_surface(s, d->id[i]);
    struct canvas_rect strip = typed_strip(surface);
    canvas_fill(surface, strip, 0xfffbfcfdu); /* the terminal's paper */
    say(surface, d->font, strip.x, strip.y + 16, TYPED_PX, d->typed[i], 0xff27313cu);
    scene_window_changed(s, d->id[i], strip);
}

void demo_key(struct demo *d, struct scene *s, uint32_t focus, uint32_t keysym) {
    const uint32_t term = 2u; /* only the terminal takes keys */
    size_t n = strlen(d->typed[term]);
    if (d->id[term] != focus) {
        return;
    }
    if (keysym >= 0x20u && keysym < 0x7fu && n < DEMO_TYPED_MAX) {
        d->typed[term][n] = (char)keysym, d->typed[term][n + 1u] = '\0';
    } else if (keysym == KEY_BACKSPACE && n > 0) {
        d->typed[term][n - 1u] = '\0';
    } else {
        return;
    }
    show_typed(d, s, term);
}
