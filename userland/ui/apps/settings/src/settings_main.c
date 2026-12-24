/* rio-settings — System Settings (plan E4.13; Matt, 2026-12-23): a list of
 * views on the left, each with its icon, and the chosen one on the right:
 * the desktop's own settings (which displayd applies as they change), and
 * what the running system says of its display, network, storage, sound,
 * itself and its updates (panes.h). A window of libui, which the desktop may
 * resize.
 *
 *   rio-settings */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "canvas.h"
#include "desktop_settings.h"
#include "effects.h"
#include "icons.h"
#include "panes.h"
#include "text.h"
#include "ui.h"

#define START_WIDTH 760
#define START_HEIGHT 480
#define WIDTH (s.win.canvas.width) /* the window as it is now */
#define HEIGHT (s.win.canvas.height)
#define SIDE_W 204
#define SIDE_ROW 40
#define SIDE_TOP (UI_CONTENT_TOP + 12)
#define PAD 26
#define VIEW_X (SIDE_W + PAD)
#define HEAD_Y (UI_CONTENT_TOP + 44)
#define ROWS_Y (UI_CONTENT_TOP + 104) /* the first fact's or control's top */
#define FACT_ROW 34
#define FACT_BAR_ROW 52 /* a fact with a bar under it */
#define VALUE_X (VIEW_X + 190)
#define TOGGLE_W 46
#define TOGGLE_H 24
#define VEIL_ROW (ROWS_Y + 64)
#define PAPER UI_PAPER
#define INK 0xff1d2633u
#define GREY 0xff667280u
#define ACCENT 0xff2d6f93u
#define TRACK 0xffc9d2dau
#define SIDE_TINT canvas_rgba(80, 100, 130, 22)
#define LIT canvas_rgba(60, 130, 210, 70)
#define REFRESH_MS 2000 /* the facts are read again this often */

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    uint32_t chosen;           /* the view shown */
    struct desktop_settings d; /* the desktop's own, as last read or set */
    uint32_t buttons;
    bool sliding;
    char trouble[80]; /* why the last save failed; empty: it did not */
} s;

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n &&
              canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* ── the desktop's settings file ───────────────────────────────────────── */

static void load_settings(void) {
    char text[DESKTOP_SETTINGS_BYTES];
    FILE *f = fopen(DESKTOP_SETTINGS_PATH, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    s.d = desktop_settings_parse(text, n);
}

/* Written beside the file and renamed over it: displayd never reads half. */
static void save_settings(void) {
    char text[DESKTOP_SETTINGS_BYTES];
    size_t n = desktop_settings_format(&s.d, text);
    FILE *f = fopen(DESKTOP_SETTINGS_PATH ".new", "w");
    bool ok = f != NULL && fwrite(text, 1, n, f) == n;
    if (f != NULL) {
        ok = fclose(f) == 0 && ok;
    }
    ok = ok && rename(DESKTOP_SETTINGS_PATH ".new", DESKTOP_SETTINGS_PATH) == 0;
    snprintf(s.trouble, sizeof s.trouble, "%.70s", ok ? "" : strerror(errno));
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static void say(int32_t x, int32_t y, float px, const char *text, canvas_color ink) {
    canvas_text(&s.win.canvas, &s.font, x, y, px, text, ink);
}

/* The list of views down the left, the chosen one picked out. */
static void draw_side(void) {
    uint32_t count = 0;
    const struct pane *p = panes(&count);
    struct canvas *c = &s.win.canvas;
    canvas_fill_over(c, (struct canvas_rect){0, UI_CONTENT_TOP, SIDE_W, HEIGHT - UI_CONTENT_TOP}, SIDE_TINT);
    for (uint32_t i = 0; i < count; i++) {
        int32_t y = SIDE_TOP + (int32_t)i * SIDE_ROW;
        if (i == s.chosen) {
            canvas_round_rect(c, (struct canvas_rect){8, y, SIDE_W - 16, SIDE_ROW - 4}, 9, LIT);
        }
        icon_draw(c, p[i].icon, 18, y + 6, 24);
        say(52, y + 24, 15.0f, p[i].name, INK);
    }
}

/* One fact: its name, its value, and its share as a bar when it has one.
 * Returns the row's height. */
static int32_t draw_fact(const struct fact *f, int32_t y) {
    struct canvas *c = &s.win.canvas;
    int32_t room = WIDTH - VALUE_X - PAD;
    say(VIEW_X, y + 16, 13.0f, f->label, GREY);
    say(VALUE_X, y + 16, 14.0f, f->value, INK);
    if (f->share < 0 || room < 40) {
        return FACT_ROW;
    }
    canvas_round_rect(c, (struct canvas_rect){VALUE_X, y + 28, room, 8}, 4, TRACK);
    canvas_round_rect(c, (struct canvas_rect){VALUE_X, y + 28, room * f->share / 100 < 8 ? 8 : room * f->share / 100, 8}, 4, ACCENT);
    return FACT_BAR_ROW;
}

static void toggle(int32_t x, int32_t y, bool on) {
    struct canvas *c = &s.win.canvas;
    canvas_round_rect(c, (struct canvas_rect){x, y, TOGGLE_W, TOGGLE_H}, TOGGLE_H / 2, on ? ACCENT : TRACK);
    canvas_round_rect(c, (struct canvas_rect){on ? x + TOGGLE_W - TOGGLE_H + 3 : x + 3, y + 3, TOGGLE_H - 6, TOGGLE_H - 6},
                      (TOGGLE_H - 6) / 2, 0xffffffffu);
}

/* The frosting slider's track: where it starts and how long it is. */
static struct canvas_rect slider_track(void) {
    return (struct canvas_rect){VIEW_X, VEIL_ROW + 34, WIDTH - VIEW_X - PAD, 4};
}

/* The desktop's own settings: the clock's form and the windows' frosting. */
static void draw_controls(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect t = slider_track();
    int32_t knob = (s.d.veil - DESKTOP_VEIL_MIN) * t.w / (DESKTOP_VEIL_MAX - DESKTOP_VEIL_MIN);
    say(VIEW_X, ROWS_Y + 17, 15.0f, "12-hour clock", INK);
    toggle(WIDTH - PAD - TOGGLE_W, ROWS_Y, s.d.clock12);
    say(VIEW_X, VEIL_ROW + 14, 15.0f, "Window frosting", INK);
    canvas_round_rect(c, t, 2, TRACK);
    canvas_round_rect(c, (struct canvas_rect){t.x, t.y, knob, 4}, 2, ACCENT);
    canvas_round_rect(c, (struct canvas_rect){t.x + knob - 8, t.y - 6, 16, 16}, 8, ACCENT);
    if (s.trouble[0] != '\0') {
        say(VIEW_X, VEIL_ROW + 80, 12.0f, s.trouble, 0xffc0392bu);
    }
}

/* The chosen view: its heading, what it is about, then its facts or controls. */
static void draw_view(void) {
    uint32_t count = 0, n = 0;
    const struct pane *p = &panes(&count)[s.chosen];
    struct fact facts[FACTS_MAX];
    int32_t y = ROWS_Y;
    say(VIEW_X, HEAD_Y, 22.0f, p->name, INK);
    say(VIEW_X, HEAD_Y + 24, 13.0f, p->about, GREY);
    if (p->controls) {
        draw_controls();
        return;
    }
    n = p->facts != NULL ? p->facts(facts) : 0;
    for (uint32_t i = 0; i < n && i < FACTS_MAX && y + FACT_ROW < HEIGHT; i++) {
        y += draw_fact(&facts[i], y);
    }
}

static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP};
    canvas_fill(&s.win.canvas, body, PAPER);
    draw_side();
    draw_view();
    ui_damage(&s.ui, &s.win, body);
}

/* ── events ────────────────────────────────────────────────────────────── */

/* The veil for a pointer at window x on the slider, held inside its range. */
static int32_t veil_at(int32_t x) {
    struct canvas_rect t = slider_track();
    int32_t v = DESKTOP_VEIL_MIN + (x - t.x) * (DESKTOP_VEIL_MAX - DESKTOP_VEIL_MIN) / (t.w > 0 ? t.w : 1);
    return v < DESKTOP_VEIL_MIN ? DESKTOP_VEIL_MIN : (v > DESKTOP_VEIL_MAX ? DESKTOP_VEIL_MAX : v);
}

/* The pointer on the desktop's controls: the toggle is pressed; the slider
 * is dragged and becomes the setting when let go. */
static void controls_pointer(const struct window_event *ev, bool down, bool pressed) {
    if (pressed && ev->y >= ROWS_Y - 6 && ev->y < ROWS_Y + TOGGLE_H + 6 && ev->x >= WIDTH - PAD - TOGGLE_W - 10) {
        s.d.clock12 = !s.d.clock12;
        save_settings();
        draw();
        return;
    }
    if (pressed && ev->y >= VEIL_ROW + 22 && ev->y < VEIL_ROW + 52 && ev->x >= VIEW_X - 8) {
        s.sliding = true;
    }
    if (s.sliding && down && veil_at(ev->x) != s.d.veil) {
        s.d.veil = veil_at(ev->x);
        draw();
    }
    if (s.sliding && !down) {
        s.sliding = false;
        save_settings();
        draw();
    }
}

static void on_pointer(const struct window_event *ev) {
    uint32_t count = 0;
    const struct pane *p = panes(&count);
    bool down = (ev->buttons & 1u) != 0, pressed = down && (s.buttons & 1u) == 0;
    int32_t row = ev->y >= SIDE_TOP ? (ev->y - SIDE_TOP) / SIDE_ROW : -1;
    s.buttons = ev->buttons;
    if (pressed && ev->x < SIDE_W && row >= 0 && row < (int32_t)count) {
        s.chosen = (uint32_t)row;
        load_settings();
        draw();
    } else if (p[s.chosen].controls && ev->x >= SIDE_W) {
        controls_pointer(ev, down, pressed);
    }
}

/* The desktop asks for a window of that size: taken when it can hold the
 * list and a view, and everything is drawn again. */
static void take_size(int32_t width, int32_t height) {
    if (width >= SIDE_W + 360 && height >= UI_CONTENT_TOP + 320 && ui_window_resize(&s.ui, &s.win, width, height) == 0) {
        draw();
    }
}

static void run(void) {
    struct window_event ev;
    for (;;) {
        int got = ui_next_event(&s.ui, &ev, REFRESH_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1 && ev.kind == EV_POINTER) {
            on_pointer(&ev);
        } else if (got == 1 && ev.kind == EV_CONFIGURE) {
            take_size(ev.x, ev.y);
        } else if (got == 0 && !s.sliding) {
            draw(); /* the facts move: uptime, traffic, what is mounted */
        }
    }
}

int main(void) {
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-settings: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, START_WIDTH, START_HEIGHT, "System Settings") != 0) {
        fprintf(stderr, "rio-settings: %s\n", strerror(errno));
        return 1;
    }
    ui_window_resizable(&s.ui, &s.win);
    load_settings();
    draw();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
