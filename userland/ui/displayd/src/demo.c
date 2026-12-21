#include "demo.h"

#include <math.h>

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
    }
    tiles(scene_surface(s, d->id[0]), d->accent[0]);
    player(scene_surface(s, d->id[2]), d->accent[2]);
    d->top = DEMO_WINDOWS - 1u;
    d->home_x = places[0].x, d->home_y = places[0].y;
    return 0;
}

bool demo_step(struct demo *d, struct scene *s, double t) {
    struct canvas *m = scene_surface(s, d->id[1]);
    scene_move(s, d->id[0], d->home_x + (int32_t)(160.0 * sin(t * 0.7)), d->home_y + (int32_t)(70.0 * sin(t * 1.4)));
    meters(m, t);
    scene_window_changed(s, d->id[1], meter_area(m));
    if (t - d->raised_at < RAISE_EVERY) {
        return false;
    }
    d->raised_at = t;
    d->top = (d->top + 1u) % DEMO_WINDOWS;
    scene_raise(s, d->id[d->top]);
    return true;
}

void demo_panel_state(const struct demo *d, struct panel_state *st) {
    st->buttons = DEMO_WINDOWS;
    for (uint32_t i = 0; i < DEMO_WINDOWS; i++) {
        st->button[i] = d->accent[i];
    }
    st->active = d->top;
}
