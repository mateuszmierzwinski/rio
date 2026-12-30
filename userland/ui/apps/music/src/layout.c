#include "layout.h"

#include <stdbool.h>
#include <stddef.h>

#define MENU_FOOT 48 /* under the window's tab (24) and the menu bar (24) */
#define TRANSPORT_Y (MENU_FOOT + LAYOUT_PAD)
#define TRANSPORT_H 104
#define EQ_Y (TRANSPORT_Y + TRANSPORT_H + LAYOUT_PAD)
#define EQ_H 162
#define TRACK_Y (EQ_Y + 46)
#define TRACK_H 88
#define LIST_Y (EQ_Y + EQ_H + LAYOUT_PAD)
#define LIST_H ((int32_t)LAYOUT_ROWS * LAYOUT_ROW_H)
#define INNER_W (LAYOUT_W - 2 * LAYOUT_PAD)
#define SLIDER_PITCH (INNER_W / (int32_t)LAYOUT_SLIDERS)
#define PRESET_W 72
#define BUTTON_Y (TRANSPORT_Y + 76)

static const struct canvas_rect none = {0, 0, 0, 0};

/* The parts there is one of each. */
static const struct canvas_rect single[LAYOUT_PARTS] = {
    [LAYOUT_TITLE] = {LAYOUT_PAD, TRANSPORT_Y, INNER_W - 176, 22},
    [LAYOUT_CLOCK] = {LAYOUT_PAD, TRANSPORT_Y + 24, INNER_W - 176, 22},
    [LAYOUT_SPECTRUM] = {LAYOUT_W - LAYOUT_PAD - 168, TRANSPORT_Y, 168, 46},
    [LAYOUT_SEEK] = {LAYOUT_PAD, TRANSPORT_Y + 52, INNER_W, 16},
    [LAYOUT_PREVIOUS] = {LAYOUT_PAD, BUTTON_Y, 44, 28},
    [LAYOUT_PLAY] = {LAYOUT_PAD + 48, BUTTON_Y, 56, 28},
    [LAYOUT_STOP] = {LAYOUT_PAD + 108, BUTTON_Y, 44, 28},
    [LAYOUT_NEXT] = {LAYOUT_PAD + 156, BUTTON_Y, 44, 28},
    [LAYOUT_SHUFFLE] = {LAYOUT_PAD + 208, BUTTON_Y, 60, 28},
    [LAYOUT_REPEAT] = {LAYOUT_PAD + 272, BUTTON_Y, 56, 28},
    [LAYOUT_VOLUME] = {LAYOUT_PAD + 336, BUTTON_Y, INNER_W - 336, 28},
    [LAYOUT_SWITCH] = {LAYOUT_PAD, EQ_Y, 44, 24},
    [LAYOUT_NOTE] = {LAYOUT_PAD, LIST_Y + LIST_H + 4, INNER_W, 22},
};

static struct canvas_rect preset_box(uint32_t index) {
    return (struct canvas_rect){LAYOUT_PAD + 52 + (int32_t)index * (PRESET_W + 6), EQ_Y, PRESET_W, 24};
}

static struct canvas_rect slider_box(uint32_t index) {
    return (struct canvas_rect){LAYOUT_PAD + (int32_t)index * SLIDER_PITCH, EQ_Y + 30, SLIDER_PITCH, EQ_H - 30};
}

static struct canvas_rect row_box(uint32_t index) {
    return (struct canvas_rect){LAYOUT_PAD, LIST_Y + (int32_t)index * LAYOUT_ROW_H, INNER_W, LAYOUT_ROW_H};
}

/* The parts there are several of: how many, and each one's box. */
static const struct {
    uint32_t count;
    struct canvas_rect (*box)(uint32_t index);
} several[LAYOUT_PARTS] = {
    [LAYOUT_PRESET] = {LAYOUT_PRESETS, preset_box},
    [LAYOUT_SLIDER] = {LAYOUT_SLIDERS, slider_box},
    [LAYOUT_ROW] = {LAYOUT_ROWS, row_box},
};

struct canvas_rect layout_box(enum layout_part part, uint32_t index) {
    if (part <= LAYOUT_NOTHING || part >= LAYOUT_PARTS) {
        return none;
    }
    if (several[part].box != NULL) {
        return index < several[part].count ? several[part].box(index) : none;
    }
    return index == 0 ? single[part] : none;
}

struct canvas_rect layout_sheet(uint32_t sheet) {
    static const struct canvas_rect sheets[3] = {
        {LAYOUT_PAD - 6, TRANSPORT_Y - 6, INNER_W + 12, TRANSPORT_H + 12},
        {LAYOUT_PAD - 6, EQ_Y - 6, INNER_W + 12, EQ_H + 12},
        {LAYOUT_PAD - 6, LIST_Y - 6, INNER_W + 12, LIST_H + 12},
    };
    return sheet < 3u ? sheets[sheet] : none;
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* Whether a press on this part does anything. */
static bool can_be_pressed(enum layout_part part) {
    return part != LAYOUT_TITLE && part != LAYOUT_CLOCK && part != LAYOUT_SPECTRUM && part != LAYOUT_NOTE;
}

struct layout_hit layout_at(int32_t x, int32_t y) {
    for (int part = LAYOUT_NOTHING + 1; part < LAYOUT_PARTS; part++) {
        uint32_t count = several[part].box != NULL ? several[part].count : 1u;
        for (uint32_t i = 0; i < count && can_be_pressed((enum layout_part)part); i++) {
            if (inside(layout_box((enum layout_part)part, i), x, y)) {
                return (struct layout_hit){(enum layout_part)part, i};
            }
        }
    }
    return (struct layout_hit){LAYOUT_NOTHING, 0};
}

struct canvas_rect layout_slider_track(uint32_t index) {
    struct canvas_rect column = slider_box(index);
    return index < LAYOUT_SLIDERS ? (struct canvas_rect){column.x + SLIDER_PITCH / 2 - 2, TRACK_Y, 4, TRACK_H} : none;
}

float layout_db_at(int32_t y) {
    int32_t down = y < TRACK_Y ? 0 : y > TRACK_Y + TRACK_H ? TRACK_H : y - TRACK_Y;
    int32_t steps = (int32_t)(2.0f * LAYOUT_DB_MAX);
    return LAYOUT_DB_MAX - (float)((down * steps + TRACK_H / 2) / TRACK_H);
}

int32_t layout_knob_y(float db) {
    float kept = !(db == db) ? 0.0f : db > LAYOUT_DB_MAX ? LAYOUT_DB_MAX : db < -LAYOUT_DB_MAX ? -LAYOUT_DB_MAX : db;
    return TRACK_Y + (int32_t)((LAYOUT_DB_MAX - kept) * (float)TRACK_H / (2.0f * LAYOUT_DB_MAX) + 0.5f);
}

/* The volume bar's track: the columns its knob's middle moves over, one a percent. */
static struct canvas_rect volume_track(void) {
    struct canvas_rect box = single[LAYOUT_VOLUME];
    return (struct canvas_rect){box.x + 10, box.y + box.h / 2 - 2, box.w - 20, 4};
}

uint32_t layout_volume_at(int32_t x) {
    struct canvas_rect t = volume_track();
    int32_t along = x < t.x ? 0 : x > t.x + t.w ? t.w : x - t.x;
    return (uint32_t)((along * (int32_t)LAYOUT_VOLUME_MAX + t.w / 2) / t.w);
}

int32_t layout_volume_x(uint32_t percent) {
    struct canvas_rect t = volume_track();
    uint32_t kept = percent > LAYOUT_VOLUME_MAX ? LAYOUT_VOLUME_MAX : percent;
    return t.x + (int32_t)(kept * (uint32_t)t.w + LAYOUT_VOLUME_MAX / 2u) / (int32_t)LAYOUT_VOLUME_MAX;
}

int64_t layout_seek_at(int32_t x, int64_t duration_ms) {
    struct canvas_rect bar = single[LAYOUT_SEEK];
    int64_t along = x < bar.x ? 0 : x > bar.x + bar.w ? bar.w : x - bar.x;
    return duration_ms > 0 ? duration_ms / bar.w * along + duration_ms % bar.w * along / bar.w : 0;
}

int32_t layout_seek_filled(int64_t position_ms, int64_t duration_ms) {
    int32_t w = single[LAYOUT_SEEK].w;
    if (duration_ms <= 0 || position_ms <= 0) {
        return 0;
    }
    return position_ms >= duration_ms ? w : (int32_t)((double)position_ms / (double)duration_ms * (double)w);
}

uint32_t layout_scroll(uint32_t top, uint32_t count, int32_t rows) {
    int64_t last_page = count > LAYOUT_ROWS ? (int64_t)count - LAYOUT_ROWS : 0, to = (int64_t)top + rows;
    return (uint32_t)(to < 0 ? 0 : to > last_page ? last_page : to);
}

uint32_t layout_scroll_to(uint32_t top, uint32_t count, uint32_t index) {
    uint32_t wanted = index < top ? index : index >= top + LAYOUT_ROWS ? index - LAYOUT_ROWS + 1u : top;
    return layout_scroll(wanted, count, 0);
}
