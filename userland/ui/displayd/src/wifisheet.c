#include "wifisheet.h"

#include <stdio.h>
#include <string.h>

#include "effects.h"
#include "look.h"

#define PAD 14
#define ROW 30
#define SWITCH_ROW 40
#define SWITCH_W 38
#define SWITCH_H 20
#define ACCENT 0xff2fc8b0u
#define SPOT_TOP (SWITCH_ROW + ROW)      /* the hotspot's row: under the switch and the status */
#define LIST_TOP (SPOT_TOP + ROW + 9)    /* under that and the dividing line */

static bool usable(const struct wifistat *s) {
    return s->adapter && !s->off;
}

/* Whether the card is a hotspot now, or set to be one. */
static bool is_hotspot(const struct wifistat *s) {
    return s->adapter && strncmp(s->state, "hotspot", 7) == 0;
}

/* The rows of the list: the networks, or one line of words. */
static uint32_t list_rows(const struct wifistat *s) {
    uint32_t n = s->count < WIFISHEET_NETS ? s->count : WIFISHEET_NETS;
    return usable(s) && n != 0 && !is_hotspot(s) ? n : 1u;
}

static int32_t foot_top(const struct wifistat *s) {
    return LIST_TOP + (int32_t)list_rows(s) * ROW + 9;
}

int32_t wifisheet_height(const struct wifistat *s) {
    return foot_top(s) + ROW + 6;
}

enum wifisheet_part wifisheet_part_at(const struct wifistat *s, int32_t x, int32_t y, uint32_t *index) {
    if (x < 0 || x >= WIFISHEET_WIDTH || y < 0 || y >= wifisheet_height(s)) {
        return WIFISHEET_NOTHING;
    }
    if (y < SWITCH_ROW) {
        return WIFISHEET_SWITCH;
    }
    if (y >= SPOT_TOP && y < SPOT_TOP + ROW) {
        return WIFISHEET_HOTSPOT;
    }
    if (y >= foot_top(s)) {
        return WIFISHEET_SETTINGS;
    }
    if (usable(s) && !is_hotspot(s) && s->count != 0 && y >= LIST_TOP && (uint32_t)((y - LIST_TOP) / ROW) < list_rows(s)) {
        *index = (uint32_t)((y - LIST_TOP) / ROW);
        return WIFISHEET_NETWORK;
    }
    return WIFISHEET_NOTHING;
}

/* A network pressed: joined when its key is kept, else System Settings' to ask for its password. */
static enum wifisheet_deed press_network(const struct wifi_net *net, struct wificonf *conf, char name[WIFI_NAME]) {
    if (!net->wpa2 || !net->known) {
        snprintf(name, WIFI_NAME, "%s", net->name);
        return WIFISHEET_OPEN;
    }
    snprintf(conf->network, sizeof conf->network, "%s", net->name);
    conf->off = false;
    return WIFISHEET_WRITE;
}

/* The hotspot's switch pressed: off when it is on; on when it was set up before; else System Settings' to set it up. */
static enum wifisheet_deed press_hotspot(const struct wifistat *s, struct wificonf *conf) {
    if (!s->adapter) {
        return WIFISHEET_NO_DEED;
    }
    if (!conf->hotspot && conf->hotspot_name[0] == '\0') {
        return WIFISHEET_OPEN;
    }
    conf->hotspot = !conf->hotspot;
    conf->off = conf->hotspot ? false : conf->off;
    return WIFISHEET_WRITE;
}

enum wifisheet_deed wifisheet_press(const struct wifistat *s, enum wifisheet_part part, uint32_t index, struct wificonf *conf,
                                    char name[WIFI_NAME]) {
    name[0] = '\0';
    switch (part) {
    case WIFISHEET_HOTSPOT:
        return press_hotspot(s, conf);
    case WIFISHEET_SWITCH:
        if (!s->adapter) {
            return WIFISHEET_NO_DEED;
        }
        conf->off = !conf->off;
        return WIFISHEET_WRITE;
    case WIFISHEET_NETWORK:
        return usable(s) && index < list_rows(s) && index < s->count ? press_network(&s->net[index], conf, name) : WIFISHEET_NO_DEED;
    case WIFISHEET_SETTINGS:
        return WIFISHEET_OPEN;
    default:
        return WIFISHEET_NO_DEED;
    }
}

uint32_t wifisheet_bars(int32_t dbm) {
    if (dbm >= -60) {
        return 3;
    }
    return dbm >= -75 ? 2 : 1;
}

void wifisheet_mark(struct canvas *c, int32_t x, int32_t y, uint32_t bars, canvas_color ink, canvas_color dim) {
    canvas_round_rect(c, (struct canvas_rect){x - 1, y + 9, 3, 3}, 1, bars > 0 ? ink : dim);
    for (int32_t k = 1; k <= 3; k++) {
        canvas_round_rect(c, (struct canvas_rect){x - 1 - 2 * k, y + 9 - 3 * k, 3 + 4 * k, 2}, 1, (uint32_t)k <= bars ? ink : dim);
    }
}

static void words(struct canvas *c, const struct canvas_font *font, int32_t x, int32_t y, const char *text, canvas_color ink) {
    if (font != NULL) {
        canvas_text(c, font, x, y, 12.5f, text, ink);
    }
}

static void draw_switch(struct canvas *c, int32_t row_top, int32_t row_tall, bool on) {
    struct canvas_rect pill = {WIFISHEET_WIDTH - PAD - SWITCH_W, row_top + (row_tall - SWITCH_H) / 2, SWITCH_W, SWITCH_H};
    canvas_round_rect(c, pill, SWITCH_H / 2, on ? ACCENT : look_field(255));
    canvas_round_rect(c, (struct canvas_rect){pill.x + (on ? SWITCH_W - SWITCH_H + 3 : 3), pill.y + 3, SWITCH_H - 6, SWITCH_H - 6},
                      (SWITCH_H - 6) / 2, on ? 0xffffffffu : look_grey());
}

/* How things stand, short enough for the sheet. */
static void standing(const struct wifistat *s, char *out, size_t room) {
    char line[WIFI_LINE];
    if (s->adapter && strcmp(s->state, "joined") == 0) {
        snprintf(out, room, "Joined: %s (%s)", s->network, s->channel > 14 ? "5 GHz" : "2.4 GHz");
        return;
    }
    wifistat_says(s, line);
    snprintf(out, room, "%.46s", line);
}

/* What stands at a network's right: joined, saved, or that a password is wanted. */
static const char *beside(const struct wifistat *s, const struct wifi_net *net) {
    if (strcmp(s->state, "joined") == 0 && strcmp(s->network, net->name) == 0) {
        return "Joined";
    }
    if (!net->wpa2) {
        return "Not WPA2";
    }
    return net->known ? "Saved" : "";
}

static void draw_list(struct canvas *c, const struct canvas_font *font, const struct wifistat *s, bool lit, uint32_t lit_index) {
    if (!usable(s) || s->count == 0 || is_hotspot(s)) {
        const char *say = !s->adapter ? "No Wi-Fi card" : (s->off ? "Wi-Fi is off" : "Listening for networks...");
        words(c, font, PAD, LIST_TOP + 20, is_hotspot(s) ? "Others can join this computer's network" : say, look_grey());
        return;
    }
    for (uint32_t i = 0; i < list_rows(s); i++) {
        const struct wifi_net *net = &s->net[i];
        int32_t y = LIST_TOP + (int32_t)i * ROW;
        if (lit && i == lit_index) {
            canvas_round_rect(c, (struct canvas_rect){6, y, WIFISHEET_WIDTH - 12, ROW}, 6, look_field(200));
        }
        wifisheet_mark(c, PAD + 7, y + 8, wifisheet_bars(net->signal), look_ink(), look_field(255));
        words(c, font, PAD + 24, y + 20, net->name, look_ink());
        words(c, font, WIFISHEET_WIDTH - PAD - 52, y + 20, beside(s, net), look_grey());
    }
}

void wifisheet_draw(struct canvas *surface, const struct canvas_font *font, const struct wifistat *s, enum wifisheet_part lit,
                    uint32_t lit_index) {
    char line[64];
    int32_t foot = foot_top(s);
    standing(s, line, sizeof line);
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(235));
    words(surface, font, PAD, 25, "Wi-Fi", look_ink());
    draw_switch(surface, 0, SWITCH_ROW, usable(s));
    words(surface, font, PAD, SWITCH_ROW + 19, line, look_grey());
    if (lit == WIFISHEET_HOTSPOT) {
        canvas_round_rect(surface, (struct canvas_rect){6, SPOT_TOP, WIFISHEET_WIDTH - 12, ROW}, 6, look_field(200));
    }
    words(surface, font, PAD, SPOT_TOP + 20, "Internet hotspot", look_ink());
    draw_switch(surface, SPOT_TOP, ROW, is_hotspot(s));
    canvas_fill(surface, (struct canvas_rect){PAD, SPOT_TOP + ROW + 4, WIFISHEET_WIDTH - 2 * PAD, 1}, look_field(255));
    draw_list(surface, font, s, lit == WIFISHEET_NETWORK, lit_index);
    canvas_fill(surface, (struct canvas_rect){PAD, foot - 5, WIFISHEET_WIDTH - 2 * PAD, 1}, look_field(255));
    if (lit == WIFISHEET_SETTINGS) {
        canvas_round_rect(surface, (struct canvas_rect){6, foot, WIFISHEET_WIDTH - 12, ROW}, 6, look_field(200));
    }
    words(surface, font, PAD, foot + 20, "Wi-Fi Settings...", look_ink());
}
