#include "btsheet.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"
#include "look.h"

#define PAD 14
#define ROW 30
#define SWITCH_ROW 40
#define SWITCH_W 38
#define SWITCH_H 20
#define ACCENT 0xff2fc8b0u
#define LINE_MAX 160u /* a status line longer than this is not one of ours */

/* ── the status file ───────────────────────────────────────────────────── */

/* `from` copied into `to` (room bytes) up to its end or the line's, cut to fit; control characters become spaces. */
static void copy_words(char *to, size_t room, const char *from, size_t n) {
    size_t kept = n < room - 1u ? n : room - 1u;
    for (size_t i = 0; i < kept; i++) {
        to[i] = (unsigned char)from[i] < 0x20u ? ' ' : from[i];
    }
    to[kept] = '\0';
}

/* Whether these 17 characters are an address: pairs of hex digits with colons between. */
static bool is_address(const char *a, size_t n) {
    if (n != BTSHEET_ADDRESS - 1u) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        bool colon_place = i % 3u == 2u;
        if (colon_place ? a[i] != ':' : strchr("0123456789abcdef", a[i]) == NULL || a[i] == '\0') {
            return false;
        }
    }
    return true;
}

/* "device <address> <random> <kind> <signal> <flags> <name...>": taken into the list when it holds together. */
static void take_device(struct btsheet_state *s, const char *rest, size_t n) {
    struct btsheet_device *d = &s->device[s->count];
    int random = 0, kind = 0, signal = 0, connected = 0, used = 0;
    char line[LINE_MAX + 1u];
    if (s->count == BTSHEET_DEVICES || n < BTSHEET_ADDRESS || !is_address(rest, BTSHEET_ADDRESS - 1u) || rest[BTSHEET_ADDRESS - 1u] != ' ') {
        return;
    }
    copy_words(line, sizeof line, rest + BTSHEET_ADDRESS, n - BTSHEET_ADDRESS);
    if (sscanf(line, "%d %d %d %d %n", &random, &kind, &signal, &connected, &used) != 4 || used == 0 || line[used] == '\0') {
        return;
    }
    memcpy(d->address, rest, BTSHEET_ADDRESS - 1u);
    d->address[BTSHEET_ADDRESS - 1u] = '\0';
    copy_words(d->name, sizeof d->name, line + used, strlen(line + used));
    d->connected = (connected & 1) != 0, d->paired = (connected & 2) != 0; /* the fifth number's first two bits */
    s->count++;
}

/* One line of the file: its first word says what the rest is. */
static void take_line(struct btsheet_state *s, const char *line, size_t n) {
    static const struct {
        const char *word;
        int what;
    } kinds[] = {{"present ", 0}, {"enabled ", 1}, {"address ", 2}, {"note ", 3}, {"device ", 4}};
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        size_t w = strlen(kinds[k].word);
        const char *rest = line + w;
        if (n <= w || strncmp(line, kinds[k].word, w) != 0) {
            continue;
        }
        switch (kinds[k].what) {
        case 0: s->present = n == w + 1u && rest[0] == '1'; break;
        case 1: s->enabled = n == w + 1u && rest[0] == '1'; break;
        case 2: if (is_address(rest, n - w)) { copy_words(s->address, sizeof s->address, rest, n - w); } break;
        case 3: copy_words(s->note, sizeof s->note, rest, n - w); break;
        default: take_device(s, rest, n - w); break;
        }
        return;
    }
}

bool btsheet_parse(const char *text, struct btsheet_state *out) {
    *out = (struct btsheet_state){0};
    while (text != NULL && *text != '\0') {
        const char *end = strchr(text, '\n');
        size_t n = end != NULL ? (size_t)(end - text) : strlen(text);
        if (n <= LINE_MAX) {
            take_line(out, text, n);
        }
        text += n + (end != NULL ? 1u : 0u);
    }
    return out->present;
}

/* ── the sheet ─────────────────────────────────────────────────────────── */

/* The rows under the switch and this device's line: the devices, or one line of words. */
static uint32_t list_rows(const struct btsheet_state *s) {
    return s->enabled && s->count != 0 ? s->count : 1u;
}

#define LIST_TOP (SWITCH_ROW + ROW + 9) /* under the switch, this device and the dividing line */

int32_t btsheet_height(const struct btsheet_state *s) {
    return LIST_TOP + (int32_t)list_rows(s) * ROW + (s->note[0] != '\0' ? ROW : 0) + 8;
}

enum btsheet_part btsheet_part_at(const struct btsheet_state *s, int32_t x, int32_t y, uint32_t *index) {
    if (x < 0 || x >= BTSHEET_WIDTH || y < 0) {
        return BTSHEET_NOTHING;
    }
    if (y < SWITCH_ROW) {
        return BTSHEET_SWITCH;
    }
    if (s->enabled && y >= LIST_TOP && (uint32_t)((y - LIST_TOP) / ROW) < s->count) {
        *index = (uint32_t)((y - LIST_TOP) / ROW);
        return BTSHEET_DEVICE;
    }
    return BTSHEET_NOTHING;
}

bool btsheet_command(const struct btsheet_state *s, enum btsheet_part part, uint32_t index, char out[BTSHEET_COMMAND]) {
    out[0] = '\0';
    if (part == BTSHEET_SWITCH && s->present) {
        snprintf(out, BTSHEET_COMMAND, "%s\n", s->enabled ? "disable" : "enable");
    } else if (part == BTSHEET_DEVICE && s->enabled && index < s->count) {
        snprintf(out, BTSHEET_COMMAND, "connect %s\n", s->device[index].address);
    }
    return out[0] != '\0';
}

static void words(struct canvas *c, const struct canvas_font *font, int32_t x, int32_t y, const char *text, canvas_color ink) {
    if (font != NULL) {
        canvas_text(c, font, x, y, 12.5f, text, ink);
    }
}

/* The switch: a pill with its knob at the right and the accent's colour when on. */
static void draw_switch(struct canvas *c, bool on) {
    struct canvas_rect pill = {BTSHEET_WIDTH - PAD - SWITCH_W, (SWITCH_ROW - SWITCH_H) / 2, SWITCH_W, SWITCH_H};
    canvas_round_rect(c, pill, SWITCH_H / 2, on ? ACCENT : look_field(255));
    canvas_round_rect(c, (struct canvas_rect){pill.x + (on ? SWITCH_W - SWITCH_H + 3 : 3), pill.y + 3, SWITCH_H - 6, SWITCH_H - 6},
                      (SWITCH_H - 6) / 2, on ? 0xffffffffu : look_grey());
}

/* The list under the line: each device, or the one line that says why there is none. */
static void draw_list(struct canvas *c, const struct canvas_font *font, const struct btsheet_state *s, bool lit, uint32_t lit_index) {
    if (!s->enabled || s->count == 0) {
        words(c, font, PAD, LIST_TOP + 20, s->enabled ? "Looking for devices..." : "Bluetooth is off", look_grey());
        return;
    }
    for (uint32_t i = 0; i < s->count; i++) {
        int32_t y = LIST_TOP + (int32_t)i * ROW;
        if (lit && i == lit_index) {
            canvas_round_rect(c, (struct canvas_rect){6, y, BTSHEET_WIDTH - 12, ROW}, 6, look_field(200));
        }
        words(c, font, PAD, y + 20, s->device[i].name, look_ink());
        if (s->device[i].connected) {
            canvas_round_rect(c, (struct canvas_rect){BTSHEET_WIDTH - PAD - 8, y + ROW / 2 - 4, 8, 8}, 4, ACCENT);
        } else if (s->device[i].paired) {
            words(c, font, BTSHEET_WIDTH - PAD - 42, y + 20, "Paired", look_grey());
        }
    }
}

void btsheet_draw(struct canvas *surface, const struct canvas_font *font, const struct btsheet_state *s, enum btsheet_part lit,
                  uint32_t lit_index) {
    char own[64];
    snprintf(own, sizeof own, "This device: %s", s->address[0] != '\0' ? s->address : "unknown");
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(235));
    words(surface, font, PAD, 25, "Bluetooth", look_ink());
    draw_switch(surface, s->enabled);
    words(surface, font, PAD, SWITCH_ROW + 19, own, look_grey());
    canvas_fill(surface, (struct canvas_rect){PAD, SWITCH_ROW + ROW + 4, BTSHEET_WIDTH - 2 * PAD, 1}, look_field(255));
    draw_list(surface, font, s, lit == BTSHEET_DEVICE, lit_index);
    if (s->note[0] != '\0') {
        words(surface, font, PAD, LIST_TOP + (int32_t)list_rows(s) * ROW + 20, s->note, look_grey());
    }
}
