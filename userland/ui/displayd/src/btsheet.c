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
#define ROWS_MAX 8u /* the devices the sheet has room for */

/* ── the sheet ─────────────────────────────────────────────────────────── */

/* The rows under the switch and this device's line: the devices, or one line of words. */
static uint32_t list_rows(const struct btstatus *s) {
    return s->enabled && s->count != 0 ? (s->count < ROWS_MAX ? s->count : ROWS_MAX) : 1u;
}

#define LIST_TOP (SWITCH_ROW + ROW + 9) /* under the switch, this device and the dividing line */

int32_t btsheet_height(const struct btstatus *s) {
    return LIST_TOP + (int32_t)list_rows(s) * ROW + (s->note[0] != '\0' ? ROW : 0) + 8;
}

enum btsheet_part btsheet_part_at(const struct btstatus *s, int32_t x, int32_t y, uint32_t *index) {
    if (x < 0 || x >= BTSHEET_WIDTH || y < 0) {
        return BTSHEET_NOTHING;
    }
    if (y < SWITCH_ROW) {
        return BTSHEET_SWITCH;
    }
    if (s->enabled && s->count != 0 && y >= LIST_TOP && (uint32_t)((y - LIST_TOP) / ROW) < list_rows(s)) {
        *index = (uint32_t)((y - LIST_TOP) / ROW);
        return BTSHEET_DEVICE;
    }
    return BTSHEET_NOTHING;
}

bool btsheet_command(const struct btstatus *s, enum btsheet_part part, uint32_t index, char out[BTSHEET_COMMAND]) {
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
static void draw_list(struct canvas *c, const struct canvas_font *font, const struct btstatus *s, bool lit, uint32_t lit_index) {
    if (!s->enabled || s->count == 0) {
        words(c, font, PAD, LIST_TOP + 20, !s->enabled ? "Bluetooth is off" : (s->searching ? "Searching for devices..." : "No devices found"), look_grey());
        return;
    }
    for (uint32_t i = 0; i < list_rows(s); i++) {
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

void btsheet_draw(struct canvas *surface, const struct canvas_font *font, const struct btstatus *s, enum btsheet_part lit,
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
