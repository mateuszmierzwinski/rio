#include "demo.h"

#include <math.h>
#include <string.h>

#include "chrome.h"
#include "effects.h"

#define METERS 14
#define RAISE_EVERY 4.0

static const struct canvas_rect places[DEMO_WINDOWS] = {
    {120, 90, 440, 300}, {700, 110, 380, 270}, {260, 400, 520, 190}};

/* Rounded tiles in the accent's family: a launcher's grid. */
static void tiles(struct canvas *s, canvas_color accent) {
    struct canvas_rect c = chrome_content(s);
    for (int32_t i = 0; i < 8; i++) {
        int32_t x = c.x + 16 + (i % 4) * ((c.w - 32) / 4), y = c.y + 18 + (i / 4) * 96;
        canvas_round_rect(s, (struct canvas_rect){x, y, (c.w - 32) / 4 - 14, 80}, 14,
                          i % 3 == 0 ? accent : canvas_rgba(255, 255, 255, (uint8_t)(110 + i * 12)));
    }
}

/* A player's card: the cover, a progress bar, a button. */
static void player(struct canvas *s, canvas_color accent) {
    struct canvas_rect c = chrome_content(s);
    canvas_round_rect(s, (struct canvas_rect){c.x + 14, c.y + 14, c.h - 28, c.h - 28}, 12, accent);
    canvas_round_rect(s, (struct canvas_rect){c.x + c.h, c.y + c.h / 2 - 3, c.w - c.h - 70, 6}, 3,
                      canvas_rgba(255, 255, 255, 120));
    canvas_round_rect(s, (struct canvas_rect){c.x + c.h, c.y + c.h / 2 - 3, (c.w - c.h - 70) * 2 / 5, 6}, 3,
                      0xffffffffu);
    canvas_round_rect(s, (struct canvas_rect){c.x + c.w - 52, c.y + c.h / 2 - 20, 40, 40}, 20, 0xfff2f4ffu);
}

/* Where the meters go: inside the content area, clear of its corners. */
static struct canvas_rect meter_area(const struct canvas *s) {
    struct canvas_rect c = chrome_content(s);
    return (struct canvas_rect){c.x + 14, c.y + 14, c.w - 28, c.h - 28};
}

static void meters(struct canvas *s, double t) {
    struct canvas_rect a = meter_area(s);
    int32_t step = a.w / METERS;
    canvas_fill(s, a, canvas_rgba(255, 255, 255, 64)); /* the veil chrome_draw put there */
    for (int32_t i = 0; i < METERS; i++) {
        double level = 0.5 + 0.45 * sin(t * (1.3 + 0.17 * i) + i);
        int32_t h = (int32_t)(level * a.h);
        canvas_round_rect(s, (struct canvas_rect){a.x + i * step + 3, a.y + a.h - h, step - 6, h}, 4,
                          canvas_rgba(80, (uint8_t)(140 + i * 7), 255, 220));
    }
}

int demo_open(struct demo *d, struct scene *s, const struct canvas_font *font) {
    static const canvas_color accents[DEMO_WINDOWS] = {0xff5b7cfau, 0xff3cc8a0u, 0xfff0789cu};
    static const char *const titles[DEMO_WINDOWS] = {"Launcher", "Meters", "Now Playing"};
    for (uint32_t i = 0; i < DEMO_WINDOWS; i++) {
        d->id[i] = scene_open(s, places[i]);
        if (d->id[i] == 0) {
            return -1;
        }
        d->accent[i] = accents[i];
        chrome_draw(scene_surface(s, d->id[i]), accents[i], s->radius, font, titles[i]);
        d->typed[i][0] = '\0';
    }
    tiles(scene_surface(s, d->id[0]), d->accent[0]);
    player(scene_surface(s, d->id[2]), d->accent[2]);
    d->font = font;
    d->top = DEMO_WINDOWS - 1u;
    d->home_x = places[0].x, d->home_y = places[0].y;
    return 0;
}

bool demo_step(struct demo *d, struct scene *s, double t, bool autopilot) {
    struct canvas *m = scene_surface(s, d->id[1]);
    meters(m, t);
    scene_window_changed(s, d->id[1], meter_area(m));
    if (!autopilot) {
        return false;
    }
    scene_move(s, d->id[0], d->home_x + (int32_t)(160.0 * sin(t * 0.7)), d->home_y + (int32_t)(70.0 * sin(t * 1.4)));
    if (t - d->raised_at < RAISE_EVERY) {
        return false;
    }
    d->raised_at = t;
    d->top = (d->top + 1u) % DEMO_WINDOWS;
    scene_raise(s, d->id[d->top]);
    return true;
}

void demo_panel_state(const struct demo *d, const struct scene *s, struct panel_state *st) {
    uint32_t top = s->windows != 0 ? s->window[s->order[s->windows - 1u]].id : 0u;
    st->buttons = DEMO_WINDOWS;
    st->active = DEMO_WINDOWS; /* none, unless a demo window is on top */
    for (uint32_t i = 0; i < DEMO_WINDOWS; i++) {
        st->button[i] = d->accent[i];
        st->active = d->id[i] == top ? i : st->active;
    }
}

#define KEY_BACKSPACE 0xff08u
#define TYPED_PX 16.0f

/* The strip at a window's foot where what was typed shows. */
static struct canvas_rect typed_strip(const struct canvas *surface) {
    struct canvas_rect c = chrome_content(surface);
    return (struct canvas_rect){c.x + 12, c.y + c.h - 30, c.w - 24, 24};
}

static void show_typed(struct demo *d, struct scene *s, uint32_t i) {
    struct canvas *surface = scene_surface(s, d->id[i]);
    struct canvas_rect strip = typed_strip(surface);
    canvas_fill(surface, strip, canvas_rgba(255, 255, 255, 64)); /* the veil under it */
    canvas_round_rect(surface, strip, 8, canvas_rgba(255, 255, 255, 120));
    if (d->font != NULL) {
        canvas_text(surface, d->font, strip.x + 8, strip.y + 17, TYPED_PX, d->typed[i], 0xff182030u);
    }
    scene_window_changed(s, d->id[i], strip);
}

void demo_key(struct demo *d, struct scene *s, uint32_t focus, uint32_t keysym) {
    for (uint32_t i = 0; i < DEMO_WINDOWS; i++) {
        size_t n = strlen(d->typed[i]);
        if (d->id[i] != focus) {
            continue;
        }
        if (keysym >= 0x20u && keysym < 0x7fu && n < DEMO_TYPED_MAX) {
            d->typed[i][n] = (char)keysym, d->typed[i][n + 1u] = '\0';
        } else if (keysym == KEY_BACKSPACE && n > 0) {
            d->typed[i][n - 1u] = '\0';
        } else {
            return;
        }
        show_typed(d, s, i);
    }
}
