#include "panel.h"

#include <stddef.h>

#define PAD 12
#define ROW_H 28
#define ROW_1 (PANEL_TOP + 8)
#define ROW_2 (ROW_1 + ROW_H + 8)
#define SHEET_TOP (ROW_2 + ROW_H + 10)
#define STATUS_H 22
#define MOST 6 /* controls in the largest group */

/* A group: a row of boxes of one size, a gap between them. */
struct group {
    int32_t x, y, each, gap;
    uint32_t count;
    const char *label[MOST];
};

static const struct group groups[PANEL_GROUPS] = {
    [PANEL_MODE] = {PAD, ROW_1, 96, 0, 3, {"Whole screen", "Region", "Window"}},
    [PANEL_DELAY] = {312, ROW_1, 48, 0, 4, {"None", "3 s", "5 s", "10 s"}},
    [PANEL_TAKE] = {516, ROW_1, 110, 0, 1, {"Take picture"}},
    [PANEL_FILE] = {642, ROW_1, 78, 6, 4, {"Save", "Save copy", "Copy path", "Discard"}},
    [PANEL_TOOL] = {PAD, ROW_2, 70, 0, 6, {"Pen", "Marker", "Arrow", "Box", "Text", "Eraser"}},
    [PANEL_COLOUR] = {446, ROW_2, 28, 0, 6, {NULL}},
    [PANEL_SIZE] = {628, ROW_2, 32, 0, 3, {NULL}},
    [PANEL_HISTORY] = {738, ROW_2, 64, 6, 2, {"Undo", "Redo"}},
};

static const int32_t delays[] = {0, 3, 5, 10};
#define DELAYS ((uint32_t)(sizeof delays / sizeof delays[0]))

static const struct group *group_of(enum panel_group group) {
    return (uint32_t)group < PANEL_GROUPS ? &groups[group] : NULL;
}

uint32_t panel_count(enum panel_group group) {
    const struct group *g = group_of(group);
    return g != NULL ? g->count : 0;
}

struct canvas_rect panel_box(enum panel_group group, uint32_t index) {
    const struct group *g = group_of(group);
    if (g == NULL || index >= g->count) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){g->x + (int32_t)index * (g->each + g->gap), g->y, g->each, ROW_H};
}

const char *panel_label(enum panel_group group, uint32_t index) {
    const struct group *g = group_of(group);
    return g != NULL && index < g->count ? g->label[index] : NULL;
}

static bool holds(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

bool panel_at(int32_t x, int32_t y, struct panel_control *hit) {
    for (uint32_t g = 0; g < PANEL_GROUPS; g++) {
        for (uint32_t i = 0; i < groups[g].count; i++) {
            if (holds(panel_box((enum panel_group)g, i), x, y)) {
                *hit = (struct panel_control){(enum panel_group)g, i};
                return true;
            }
        }
    }
    return false;
}

int32_t panel_delay_seconds(uint32_t index) {
    return index < DELAYS ? delays[index] : 0;
}

uint32_t panel_delay_choice(int32_t seconds) {
    for (uint32_t i = 0; i < DELAYS; i++) {
        if (delays[i] == seconds) {
            return i;
        }
    }
    return 0;
}

struct canvas_rect panel_sheet(void) {
    return (struct canvas_rect){PAD, SHEET_TOP, PANEL_W - 2 * PAD, PANEL_H - SHEET_TOP - STATUS_H - 2 * 8};
}

struct canvas_rect panel_status(void) {
    return (struct canvas_rect){PAD, PANEL_H - STATUS_H - 8, PANEL_W - 2 * PAD, STATUS_H};
}
