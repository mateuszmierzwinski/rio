/* keyboard: every row is fifteen keys wide, keys are found by what they type, places do not overlap. */
#include "keyboard.h"

#include "check.h"

static void test_every_row_fills_the_board(void) {
    uint32_t width[KEYBOARD_ROWS] = {0};
    uint32_t keys = 0;
    for (uint32_t i = 0; keyboard_key(i) != NULL; i++) {
        const struct key_cap *key = keyboard_key(i);
        CHECK(key->row < KEYBOARD_ROWS && key->at == width[key->row] && key->width != 0);
        width[key->row] += key->width;
        keys++;
    }
    CHECK(keys == KEYBOARD_KEYS && keyboard_key(KEYBOARD_KEYS) == NULL);
    for (uint32_t row = 0; row < KEYBOARD_ROWS; row++) {
        CHECK(width[row] == KEYBOARD_QUARTERS);
    }
}

static void test_finding_keys(void) {
    int32_t f = keyboard_find('f'), space = keyboard_find(' '), left = keyboard_find_shift(SHIFT_LEFT);
    CHECK(f != KEYBOARD_NONE && keyboard_key((uint32_t)f)->shifted == 'F' && keyboard_key((uint32_t)f)->finger == FINGER_LEFT_INDEX);
    CHECK(space != KEYBOARD_NONE && keyboard_key((uint32_t)space)->kind == KEY_SPACE_BAR);
    CHECK(left != KEYBOARD_NONE && keyboard_key((uint32_t)left)->kind == KEY_SHIFT_LEFT);
    CHECK(keyboard_key((uint32_t)keyboard_find_shift(SHIFT_RIGHT))->finger == FINGER_RIGHT_LITTLE);
}

static void test_what_is_not_on_the_board(void) {
    CHECK(keyboard_find('F') == KEYBOARD_NONE && keyboard_find('\0') == KEYBOARD_NONE && keyboard_find('\n') == KEYBOARD_NONE);
    CHECK(keyboard_find_shift(SHIFT_NONE) == KEYBOARD_NONE);
}

static void test_places_stay_on_the_board_apart(void) {
    struct canvas_rect board = {100, 50, 660, 220};
    struct canvas_rect before = {0, 0, 0, 0};
    for (uint32_t i = 0; i < KEYBOARD_KEYS; i++) {
        const struct key_cap *key = keyboard_key(i);
        struct canvas_rect at = keyboard_place(key, board);
        CHECK(at.x >= board.x && at.x + at.w <= board.x + board.w && at.y >= board.y && at.y + at.h <= board.y + board.h);
        CHECK(at.w > 0 && at.h > 0);
        CHECK(i == 0 || key->at == 0 || at.x >= before.x + before.w);
        before = at;
    }
}

int main(void) {
    RUN(test_every_row_fills_the_board);
    RUN(test_finding_keys);
    RUN(test_what_is_not_on_the_board);
    RUN(test_places_stay_on_the_board_apart);
    return check_failures != 0;
}
