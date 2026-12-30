#include "layout.h"

#define CARD_W 230
#define CARD_H 66
#define CARD_GAP 8
#define CARDS_TOP 104
#define BUTTON_GAP 16

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* How many characters the line starting at `start` takes: whole words while they fit, one cut word otherwise. */
static uint32_t line_length(const char *text, uint32_t start, uint32_t length, uint32_t columns) {
    uint32_t most = length - start < columns ? length - start : columns, cut = most;
    if (start + most == length) {
        return most;
    }
    while (cut > 0 && text[start + cut - 1u] != ' ') {
        cut--;
    }
    return cut != 0 ? cut : most;
}

uint32_t layout_wrap(const char *text, uint32_t length, uint32_t columns, struct layout_line *line, uint32_t room) {
    uint32_t lines = 0, start = 0;
    while (columns != 0 && start < length && lines < room && start <= UINT16_MAX) {
        uint32_t taken = line_length(text, start, length, columns);
        line[lines++] = (struct layout_line){(uint16_t)start, (uint16_t)taken};
        start += taken;
    }
    return lines;
}

uint32_t layout_line_of(const struct layout_line *line, uint32_t lines, uint32_t at) {
    for (uint32_t i = 0; i < lines; i++) {
        if (at < (uint32_t)line[i].start + line[i].length) {
            return i;
        }
    }
    return lines != 0 ? lines - 1u : 0;
}

uint32_t layout_first_shown(uint32_t lines, uint32_t current, uint32_t shown) {
    uint32_t first = current != 0 ? current - 1u : 0;
    if (lines <= shown) {
        return 0;
    }
    return first + shown > lines ? lines - shown : first;
}

struct canvas_rect layout_lesson_card(uint32_t index) {
    int32_t column = (int32_t)(index % LAYOUT_LESSON_COLUMNS), row = (int32_t)(index / LAYOUT_LESSON_COLUMNS);
    int32_t left = (LAYOUT_W - LAYOUT_LESSON_COLUMNS * CARD_W - (LAYOUT_LESSON_COLUMNS - 1) * CARD_GAP) / 2;
    return (struct canvas_rect){left + column * (CARD_W + CARD_GAP), CARDS_TOP + row * (CARD_H + CARD_GAP), CARD_W, CARD_H};
}

int32_t layout_lesson_at(uint32_t lessons, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < lessons; i++) {
        if (inside(layout_lesson_card(i), x, y)) {
            return (int32_t)i;
        }
    }
    return LAYOUT_NONE;
}

struct canvas_rect layout_text_panel(void) {
    return (struct canvas_rect){LAYOUT_PAD, 112, LAYOUT_W - 2 * LAYOUT_PAD, 160};
}

struct canvas_rect layout_text_cell(uint32_t column, uint32_t shown_line) {
    struct canvas_rect panel = layout_text_panel();
    int32_t left = panel.x + (panel.w - (int32_t)LAYOUT_TEXT_COLUMNS * LAYOUT_TEXT_PITCH) / 2;
    return (struct canvas_rect){left + (int32_t)column * LAYOUT_TEXT_PITCH, panel.y + 16 + (int32_t)shown_line * 44, LAYOUT_TEXT_PITCH, 40};
}

struct canvas_rect layout_board(void) {
    return (struct canvas_rect){170, 296, 660, 220};
}

struct canvas_rect layout_hand(bool left) {
    return (struct canvas_rect){left ? 22 : 842, 296, 136, 220};
}

struct canvas_rect layout_figure(uint32_t index) {
    int32_t right = LAYOUT_W - LAYOUT_PAD, step = 128;
    return (struct canvas_rect){right - step * (int32_t)(LAYOUT_FIGURES - index) + 8, 58, step - 8, 44};
}

struct canvas_rect layout_card(void) {
    return (struct canvas_rect){220, 92, 560, 450};
}

struct canvas_rect layout_button(uint32_t index, uint32_t count, int32_t y) {
    int32_t all = (int32_t)count * LAYOUT_BUTTON_W + ((int32_t)count - 1) * BUTTON_GAP;
    int32_t left = (LAYOUT_W - all) / 2 + (int32_t)index * (LAYOUT_BUTTON_W + BUTTON_GAP);
    return (struct canvas_rect){left, y, LAYOUT_BUTTON_W, LAYOUT_BUTTON_H};
}

int32_t layout_button_at(uint32_t count, int32_t y, int32_t px, int32_t py) {
    for (uint32_t i = 0; i < count; i++) {
        if (inside(layout_button(i, count, y), px, py)) {
            return (int32_t)i;
        }
    }
    return LAYOUT_NONE;
}

struct canvas_rect layout_name_field(void) {
    return (struct canvas_rect){350, 150, 300, 44};
}

struct canvas_rect layout_learner_row(uint32_t index) {
    return (struct canvas_rect){350, 256 + (int32_t)index * 40, 300, 34};
}

int32_t layout_learner_at(uint32_t learners, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < learners; i++) {
        if (inside(layout_learner_row(i), x, y)) {
            return (int32_t)i;
        }
    }
    return LAYOUT_NONE;
}
