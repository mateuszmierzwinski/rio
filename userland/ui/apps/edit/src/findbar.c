#include "findbar.h"

#define PAD 12
#define LABEL_W 64   /* "Find", "Replace" before their boxes */
#define BOX_H 24
#define BUTTON_W 30
#define GAP 4
#define COUNT_W 92
#define RIGHT_W (COUNT_W + 4 * (BUTTON_W + GAP) + PAD) /* right of the boxes: the count and the first row's four buttons */

/* A part's place: its row, and its left edge and width counted from the boxes' right end (the boxes themselves: 0, 0). */
static const struct {
    int32_t row, after_box, width;
    const char *label;
} place[FINDBAR_PARTS] = {
    [FINDBAR_FIND] = {0, 0, 0, "Find"},
    [FINDBAR_COUNT] = {0, GAP + 4, COUNT_W - 8, ""},
    [FINDBAR_PREVIOUS] = {0, COUNT_W + GAP, BUTTON_W, "<"},
    [FINDBAR_NEXT] = {0, COUNT_W + GAP + (BUTTON_W + GAP), BUTTON_W, ">"},
    [FINDBAR_CASE] = {0, COUNT_W + GAP + 2 * (BUTTON_W + GAP), BUTTON_W, "Aa"},
    [FINDBAR_CLOSE] = {0, COUNT_W + GAP + 3 * (BUTTON_W + GAP), BUTTON_W, "x"},
    [FINDBAR_REPLACEMENT] = {1, 0, 0, "Replace"},
    [FINDBAR_REPLACE] = {1, GAP + 4, 84, "Replace"},
    [FINDBAR_REPLACE_ALL] = {1, GAP + 4 + 84 + GAP, 44, "All"},
};

int32_t findbar_height(bool open, bool replacing) {
    return !open ? 0 : replacing ? 2 * FINDBAR_ROW : FINDBAR_ROW;
}

struct canvas_rect findbar_rect(struct canvas_rect bar, enum findbar_part part) {
    int32_t box_x = bar.x + PAD + LABEL_W, box_w = bar.w - PAD - LABEL_W - RIGHT_W;
    int32_t y;
    if (part <= FINDBAR_NOTHING || part >= FINDBAR_PARTS) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    box_w = box_w > 40 ? box_w : 40;
    y = bar.y + place[part].row * FINDBAR_ROW + (FINDBAR_ROW - BOX_H) / 2;
    if (place[part].width == 0) {
        return (struct canvas_rect){box_x, y, box_w, BOX_H};
    }
    return (struct canvas_rect){box_x + box_w + place[part].after_box, y, place[part].width, BOX_H};
}

enum findbar_part findbar_at(struct canvas_rect bar, bool replacing, int32_t x, int32_t y) {
    for (int part = FINDBAR_FIND; part < (replacing ? FINDBAR_PARTS : FINDBAR_REPLACEMENT); part++) {
        struct canvas_rect r = findbar_rect(bar, (enum findbar_part)part);
        if (part != FINDBAR_COUNT && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
            return (enum findbar_part)part;
        }
    }
    return FINDBAR_NOTHING;
}

const char *findbar_label(enum findbar_part part) {
    return part > FINDBAR_NOTHING && part < FINDBAR_PARTS ? place[part].label : "";
}
