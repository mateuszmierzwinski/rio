#include "layout.h"

#define LEFT 10
#define RIGHT_X 660
#define RIGHT_W 510
#define FIELD_Y 56
#define CONTROL_Y 462
#define CONTROL_H 28
#define CMDLINE_Y 496
#define LOG_Y 530
#define TUTOR_H 300
#define HEADER_Y 362
#define EDITOR_Y 394
#define BOTTOM 640
#define NOWHERE ((struct canvas_rect){0, 0, 0, 0})

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return r.w > 0 && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static struct canvas_rect speed_box(uint32_t index) {
    return index < LAYOUT_SPEEDS ? (struct canvas_rect){LEFT + 150 + (int32_t)index * 66, CONTROL_Y, 64, CONTROL_H} : NOWHERE;
}

static struct canvas_rect tutor_button_box(uint32_t index) {
    struct canvas_rect row = {RIGHT_X + 6, FIELD_Y + TUTOR_H - 34, 98, CONTROL_H};
    row.x += (int32_t)index * 100;
    return index < LAYOUT_TUTOR_BUTTONS ? row : NOWHERE;
}

static struct canvas_rect style_box(uint32_t index) {
    static const struct canvas_rect boxes[LAYOUT_STYLES] = {{RIGHT_X + 84, HEADER_Y, 112, CONTROL_H},
                                                           {RIGHT_X + 198, HEADER_Y, 80, CONTROL_H}};
    return index < LAYOUT_STYLES ? boxes[index] : NOWHERE;
}

struct canvas_rect layout_box(enum layout_part part, uint32_t index) {
    static const struct canvas_rect fixed[PARTS] = {
        [PART_FIELD] = {LEFT, FIELD_Y, LAYOUT_FIELD_W, LAYOUT_FIELD_H},
        [PART_CLEAR] = {LEFT, CONTROL_Y, 72, CONTROL_H},
        [PART_NEXT_STEP] = {LEFT + 150 + 4 * 66 + 12, CONTROL_Y, 96, CONTROL_H},
        [PART_CMDLINE] = {LEFT, CMDLINE_Y, LAYOUT_FIELD_W, CONTROL_H},
        [PART_LOG] = {LEFT, LOG_Y, LAYOUT_FIELD_W, BOTTOM - LOG_Y},
        [PART_RUN] = {RIGHT_X + RIGHT_W - 150, HEADER_Y, 72, CONTROL_H},
        [PART_STOP] = {RIGHT_X + RIGHT_W - 74, HEADER_Y, 72, CONTROL_H},
        [PART_EDITOR] = {RIGHT_X, EDITOR_Y, RIGHT_W, BOTTOM - EDITOR_Y},
    };
    if (part == PART_SPEED) {
        return speed_box(index);
    }
    if (part == PART_TUTOR_BUTTON) {
        return tutor_button_box(index);
    }
    if (part == PART_STYLE) {
        return style_box(index);
    }
    return part < PARTS && index == 0 ? fixed[part] : NOWHERE;
}

struct layout_hit layout_at(int32_t x, int32_t y) {
    static const uint8_t counts[PARTS] = {[PART_FIELD] = 1, [PART_CLEAR] = 1, [PART_SPEED] = LAYOUT_SPEEDS,
                                          [PART_NEXT_STEP] = 1, [PART_CMDLINE] = 1, [PART_LOG] = 1,
                                          [PART_TUTOR_BUTTON] = LAYOUT_TUTOR_BUTTONS, [PART_STYLE] = LAYOUT_STYLES,
                                          [PART_RUN] = 1, [PART_STOP] = 1, [PART_EDITOR] = 1};
    for (uint32_t part = PART_FIELD; part <= PART_EDITOR; part++) {
        for (uint32_t index = 0; index < counts[part]; index++) {
            if (inside(layout_box((enum layout_part)part, index), x, y)) {
                return (struct layout_hit){(enum layout_part)part, index};
            }
        }
    }
    return (struct layout_hit){PART_NONE, 0};
}

struct canvas_rect layout_tutor(void) {
    return (struct canvas_rect){RIGHT_X, FIELD_Y, RIGHT_W, TUTOR_H};
}

struct canvas_rect layout_title(void) {
    return (struct canvas_rect){RIGHT_X + 10, FIELD_Y + 4, RIGHT_W - 20, 24};
}

struct canvas_rect layout_portrait(void) {
    return (struct canvas_rect){RIGHT_X + 4, FIELD_Y + 34, 138, 226};
}

struct canvas_rect layout_bubble(void) {
    return (struct canvas_rect){RIGHT_X + 146, FIELD_Y + 34, RIGHT_W - 152, 226};
}

struct canvas_rect layout_card(bool large) {
    int32_t w = large ? 900 : 460, h = large ? 520 : 170;
    return (struct canvas_rect){(LAYOUT_W - w) / 2, LAYOUT_TOP + (LAYOUT_H - LAYOUT_TOP - h) / 2, w, h};
}

/* A card's close box, at its top right. */
static struct canvas_rect card_close(struct canvas_rect card) {
    return (struct canvas_rect){card.x + card.w - 92, card.y + 12, 80, CONTROL_H};
}

/* A lesson's row on the lesson list: two columns of twelve. */
static struct canvas_rect card_lesson(struct canvas_rect card, uint32_t index) {
    int32_t column = (int32_t)(index / 12u), row = (int32_t)(index % 12u);
    return (struct canvas_rect){card.x + 24 + column * 430, card.y + 64 + row * 36, 420, 32};
}

/* An answer's button on a question. */
static struct canvas_rect card_answer(struct canvas_rect card, uint32_t index) {
    return (struct canvas_rect){card.x + card.w - 260 + (int32_t)index * 124, card.y + card.h - 46, 116, 30};
}

struct canvas_rect layout_card_part(bool large, enum layout_part part, uint32_t index) {
    struct canvas_rect card = layout_card(large);
    if (part == PART_CARD_CLOSE && large) {
        return card_close(card);
    }
    if (part == PART_CARD_LESSON && large && index < LAYOUT_CARD_LESSONS) {
        return card_lesson(card, index);
    }
    if (part == PART_CARD_ANSWER && !large && index < LAYOUT_ANSWERS) {
        return card_answer(card, index);
    }
    return part == PART_CARD ? card : NOWHERE;
}

struct layout_hit layout_card_at(bool large, uint32_t lessons, int32_t x, int32_t y) {
    if (!inside(layout_card(large), x, y)) {
        return (struct layout_hit){PART_NONE, 0};
    }
    if (inside(layout_card_part(large, PART_CARD_CLOSE, 0), x, y)) {
        return (struct layout_hit){PART_CARD_CLOSE, 0};
    }
    for (uint32_t i = 0; i < lessons; i++) {
        if (inside(layout_card_part(large, PART_CARD_LESSON, i), x, y)) {
            return (struct layout_hit){PART_CARD_LESSON, i};
        }
    }
    for (uint32_t i = 0; i < LAYOUT_ANSWERS; i++) {
        if (inside(layout_card_part(large, PART_CARD_ANSWER, i), x, y)) {
            return (struct layout_hit){PART_CARD_ANSWER, i};
        }
    }
    return (struct layout_hit){PART_CARD, 0};
}

void layout_editor_cell(int32_t x, int32_t y, uint32_t *row, uint32_t *column) {
    struct canvas_rect box = layout_box(PART_EDITOR, 0);
    int32_t dx = x - box.x - LAYOUT_GUTTER - 4 + LAYOUT_EDITOR_PITCH / 2, dy = y - box.y - 6;
    *row = dy > 0 ? (uint32_t)(dy / LAYOUT_ROW) : 0u;
    *column = dx > 0 ? (uint32_t)(dx / LAYOUT_EDITOR_PITCH) : 0u;
}
