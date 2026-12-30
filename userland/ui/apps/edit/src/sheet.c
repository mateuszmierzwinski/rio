#include "sheet.h"

#include "keys.h"

#define PAD 16
#define GAP 10

struct canvas_rect sheet_card(int32_t width, int32_t height, int32_t top) {
    return (struct canvas_rect){(width - SHEET_W) / 2, top + (height - top - SHEET_H) / 2, SHEET_W, SHEET_H};
}

struct canvas_rect sheet_button(struct canvas_rect card, enum sheet_answer answer) {
    int32_t place = (int32_t)answer - 1, row_w = 3 * SHEET_BUTTON_W + 2 * GAP;
    if (answer <= SHEET_NO_ANSWER || answer >= SHEET_ANSWERS) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){card.x + (card.w - row_w) / 2 + place * (SHEET_BUTTON_W + GAP),
                                card.y + card.h - PAD - SHEET_BUTTON_H, SHEET_BUTTON_W, SHEET_BUTTON_H};
}

enum sheet_answer sheet_answer_at(struct canvas_rect card, int32_t x, int32_t y) {
    for (int answer = SHEET_SAVE; answer < SHEET_ANSWERS; answer++) {
        struct canvas_rect b = sheet_button(card, (enum sheet_answer)answer);
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
            return (enum sheet_answer)answer;
        }
    }
    return SHEET_NO_ANSWER;
}

enum sheet_answer sheet_answer_of_key(uint32_t keysym) {
    switch (keys_lower(keysym)) {
    case KEY_RETURN:
    case KEY_KEYPAD_ENTER: return SHEET_SAVE;
    case KEY_ESCAPE: return SHEET_CANCEL;
    case 'd':
    case 'n': return SHEET_DISCARD;
    default: return SHEET_NO_ANSWER;
    }
}

const char *sheet_label(enum sheet_answer answer) {
    static const char *const label[SHEET_ANSWERS] = {"", "Save", "Don't save", "Cancel"};
    return answer < SHEET_ANSWERS ? label[answer] : "";
}

struct canvas_rect sheet_field(struct canvas_rect card) {
    return (struct canvas_rect){card.x + 20, card.y + 76, card.w - 40, SHEET_BUTTON_H};
}
