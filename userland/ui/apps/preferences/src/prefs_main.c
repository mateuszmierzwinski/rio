/* rio-preferences — Preferences: a window (libui) on the desktop's settings
 * (desktop_settings.h, which displayd watches): the clock's form and how
 * frosted windows are, each applied as it is changed; and what this machine
 * is, read from the running system.
 *
 *   rio-preferences */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "canvas.h"
#include "desktop_settings.h"
#include "effects.h"
#include "text.h"
#include "ui.h"

#define WIDTH 440
#define HEIGHT 360
#define PAD 22
#define PAPER 0xe6e6e6e6u
#define INK 0xff1d2633u
#define GREY 0xff667280u
#define ACCENT 0xff2d6f93u
#define TRACK 0xffc9d2dau
#define CLOCK_Y (UI_CONTENT_TOP + 34)   /* each row's top */
#define VEIL_Y (UI_CONTENT_TOP + 94)
#define ABOUT_Y (UI_CONTENT_TOP + 184)
#define TOGGLE_W 46
#define TOGGLE_H 24
#define SLIDER_X PAD
#define SLIDER_W (WIDTH - 2 * PAD)

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct desktop_settings s;
    uint32_t buttons;
    bool sliding;
    char saved[80]; /* why the last save failed; empty: it did not */
} p;

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (p.font_bytes = malloc((size_t)n)) != NULL &&
              fread(p.font_bytes, 1, (size_t)n, file) == (size_t)n &&
              canvas_font_load(&p.font, p.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* ── the settings file ─────────────────────────────────────────────────── */

static void load(void) {
    char text[DESKTOP_SETTINGS_BYTES];
    FILE *f = fopen(DESKTOP_SETTINGS_PATH, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text, f) : 0;
    if (f != NULL) {
        fclose(f);
    }
    p.s = desktop_settings_parse(text, n);
}

/* Written beside the file and renamed over it: displayd never reads half. */
static void save(void) {
    char text[DESKTOP_SETTINGS_BYTES];
    size_t n = desktop_settings_format(&p.s, text);
    FILE *f = fopen(DESKTOP_SETTINGS_PATH ".new", "w");
    bool ok = f != NULL && fwrite(text, 1, n, f) == n;
    if (f != NULL) {
        ok = fclose(f) == 0 && ok;
    }
    ok = ok && rename(DESKTOP_SETTINGS_PATH ".new", DESKTOP_SETTINGS_PATH) == 0;
    snprintf(p.saved, sizeof p.saved, "%.70s", ok ? "" : strerror(errno));
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static void toggle(struct canvas *c, int32_t x, int32_t y, bool on) {
    canvas_round_rect(c, (struct canvas_rect){x, y, TOGGLE_W, TOGGLE_H}, TOGGLE_H / 2, on ? ACCENT : TRACK);
    canvas_round_rect(c, (struct canvas_rect){on ? x + TOGGLE_W - TOGGLE_H + 3 : x + 3, y + 3, TOGGLE_H - 6, TOGGLE_H - 6},
                      (TOGGLE_H - 6) / 2, 0xffffffffu);
}

/* Where the slider's knob is for the veil now, from the track's left. */
static int32_t knob_x(void) {
    return (p.s.veil - DESKTOP_VEIL_MIN) * SLIDER_W / (DESKTOP_VEIL_MAX - DESKTOP_VEIL_MIN);
}

static void slider(struct canvas *c, int32_t y) {
    int32_t k = knob_x();
    canvas_round_rect(c, (struct canvas_rect){SLIDER_X, y + 6, SLIDER_W, 4}, 2, TRACK);
    canvas_round_rect(c, (struct canvas_rect){SLIDER_X, y + 6, k, 4}, 2, ACCENT);
    canvas_round_rect(c, (struct canvas_rect){SLIDER_X + k - 8, y, 16, 16}, 8, ACCENT);
}

/* What this machine is: the kernel's own words, its memory, its name. */
static void about(struct canvas *c, int32_t y) {
    struct utsname u;
    struct sysinfo si;
    char line[128];
    canvas_text(c, &p.font, PAD, y, 16.0f, "About this computer", INK);
    if (uname(&u) == 0) {
        snprintf(line, sizeof line, "%.24s %.24s on %.24s (%.16s)", u.sysname, u.release, u.nodename, u.machine);
        canvas_text(c, &p.font, PAD, y + 26, 13.0f, line, GREY);
    }
    if (sysinfo(&si) == 0) {
        unsigned long long unit = si.mem_unit != 0 ? si.mem_unit : 1u;
        snprintf(line, sizeof line, "Memory: %llu MiB, %llu MiB free", (unsigned long long)si.totalram * unit >> 20,
                 (unsigned long long)si.freeram * unit >> 20);
        canvas_text(c, &p.font, PAD, y + 48, 13.0f, line, GREY);
        snprintf(line, sizeof line, "Running for %ld min, %d processes", si.uptime / 60, (int)si.procs);
        canvas_text(c, &p.font, PAD, y + 70, 13.0f, line, GREY);
    }
}

static void draw(void) {
    struct canvas *c = &p.win.canvas;
    canvas_fill(c, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP}, PAPER);
    canvas_text(c, &p.font, PAD, CLOCK_Y + 17, 16.0f, "12-hour clock", INK);
    toggle(c, WIDTH - PAD - TOGGLE_W, CLOCK_Y, p.s.clock12);
    canvas_fill_over(c, (struct canvas_rect){PAD, CLOCK_Y + 42, WIDTH - 2 * PAD, 1}, 0x3013171bu);
    canvas_text(c, &p.font, PAD, VEIL_Y + 12, 16.0f, "Window frosting", INK);
    slider(c, VEIL_Y + 30);
    canvas_fill_over(c, (struct canvas_rect){PAD, VEIL_Y + 68, WIDTH - 2 * PAD, 1}, 0x3013171bu);
    about(c, ABOUT_Y);
    if (p.saved[0] != '\0') {
        canvas_text(c, &p.font, PAD, HEIGHT - 14, 12.0f, p.saved, 0xffc0392bu);
    }
    ui_damage(&p.ui, &p.win, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP});
}

/* ── events ────────────────────────────────────────────────────────────── */

/* The veil for a pointer at window x on the slider, held inside its range. */
static int32_t veil_at(int32_t x) {
    int32_t v = DESKTOP_VEIL_MIN + (x - SLIDER_X) * (DESKTOP_VEIL_MAX - DESKTOP_VEIL_MIN) / SLIDER_W;
    return v < DESKTOP_VEIL_MIN ? DESKTOP_VEIL_MIN : (v > DESKTOP_VEIL_MAX ? DESKTOP_VEIL_MAX : v);
}

static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, pressed = down && (p.buttons & 1u) == 0;
    p.buttons = ev->buttons;
    if (pressed && ev->y >= CLOCK_Y - 6 && ev->y < CLOCK_Y + TOGGLE_H + 6 && ev->x >= WIDTH - PAD - TOGGLE_W - 10) {
        p.s.clock12 = !p.s.clock12;
        save();
        draw();
        return;
    }
    if (pressed && ev->y >= VEIL_Y + 20 && ev->y < VEIL_Y + 58) {
        p.sliding = true;
    }
    if (p.sliding && down && veil_at(ev->x) != p.s.veil) {
        p.s.veil = veil_at(ev->x);
        draw();
    }
    if (p.sliding && !down) { /* let go: now it is the setting */
        p.sliding = false;
        save();
        draw();
    }
}

static void run(void) {
    struct window_event ev;
    for (;;) {
        int got = ui_next_event(&p.ui, &ev, 5000);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1 && ev.kind == EV_POINTER) {
            on_pointer(&ev);
        } else if (got == 0) {
            draw(); /* the About lines age */
        }
    }
}

int main(void) {
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-preferences: no font\n");
        return 1;
    }
    if (ui_connect(&p.ui) != 0 || ui_window_open(&p.ui, &p.win, WIDTH, HEIGHT, "Preferences") != 0) {
        fprintf(stderr, "rio-preferences: %s\n", strerror(errno));
        return 1;
    }
    load();
    draw();
    run();
    ui_window_close(&p.ui, &p.win);
    ui_disconnect(&p.ui);
    return 0;
}
