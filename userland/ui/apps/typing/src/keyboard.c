#include "keyboard.h"

#include <stddef.h>
#include <string.h>

/* The named keys at a row's two ends: the word and the width in quarters. An end with no width has no key. */
struct row_ends {
    const char *left;
    uint8_t left_width;
    const char *right;
    uint8_t right_width;
};

static const struct row_ends ends[FINGERS_ROWS] = {
    {NULL, 0, "Backspace", 8}, {"Tab", 6, NULL, 0}, {"Caps", 7, "Enter", 9}, {"Shift", 9, "Shift", 11}};

static struct key_cap caps[KEYBOARD_KEYS];
static uint32_t made;

/* One more key at the end of a row; the row's width so far moves on by it. */
static void add(struct key_cap key, uint8_t *row_width) {
    key.at = *row_width;
    *row_width = (uint8_t)(*row_width + key.width);
    if (made < KEYBOARD_KEYS) {
        caps[made++] = key;
    }
}

static struct key_cap named(const char *name, uint8_t row, uint8_t width) {
    return (struct key_cap){.kind = KEY_NAMED, .name = name, .finger = FINGERS, .row = row, .width = width};
}

/* A named key at a row's end; the two Shift keys know which they are. */
static struct key_cap end_key(const char *name, uint8_t row, uint8_t width, bool left) {
    struct key_cap key = named(name, row, width);
    if (strcmp(name, "Shift") == 0) {
        key.kind = left ? KEY_SHIFT_LEFT : KEY_SHIFT_RIGHT;
        key.finger = fingers_of_shift(left ? SHIFT_LEFT : SHIFT_RIGHT);
    }
    return key;
}

/* The key that types `plain[column]`: a whole key wide, but the last of the second row, which fills the row. */
static struct key_cap typing_key(uint8_t row, size_t column, uint8_t width) {
    struct fingering f = {0};
    const char *plain = fingers_row(row, false);
    (void)fingers_for(plain[column], &f);
    return (struct key_cap){KEY_TYPES, plain[column], fingers_row(row, true)[column], NULL, f.finger, row, 0, width};
}

static void make_a_typing_row(uint8_t row) {
    const char *plain = fingers_row(row, false);
    size_t keys = strlen(plain);
    uint8_t width = 0;
    if (ends[row].left_width != 0) {
        add(end_key(ends[row].left, row, ends[row].left_width, true), &width);
    }
    for (size_t column = 0; column < keys; column++) {
        bool fills = ends[row].right_width == 0 && column + 1u == keys;
        add(typing_key(row, column, fills ? (uint8_t)(KEYBOARD_QUARTERS - width) : 4), &width);
    }
    if (ends[row].right_width != 0) {
        add(end_key(ends[row].right, row, ends[row].right_width, false), &width);
    }
}

/* The foot row: the space bar between the keys the course never asks for. */
static void make_the_foot_row(void) {
    static const char *const left[] = {"Ctrl", "", "Alt"}, *const right[] = {"Alt", "", "", "Ctrl"};
    uint8_t width = 0;
    for (uint32_t i = 0; i < 3u; i++) {
        add(named(left[i], FINGERS_ROWS, 5), &width);
    }
    add((struct key_cap){KEY_SPACE_BAR, ' ', ' ', NULL, FINGER_RIGHT_THUMB, FINGERS_ROWS, 0, 25}, &width);
    for (uint32_t i = 0; i < 4u; i++) {
        add(named(right[i], FINGERS_ROWS, 5), &width);
    }
}

/* The board made the first time anything asks for it. */
static void make_the_board(void) {
    if (made != 0) {
        return;
    }
    for (uint8_t row = 0; row < FINGERS_ROWS; row++) {
        make_a_typing_row(row);
    }
    make_the_foot_row();
}

const struct key_cap *keyboard_key(uint32_t index) {
    make_the_board();
    return index < made ? &caps[index] : NULL;
}

int32_t keyboard_find(char base) {
    make_the_board();
    for (uint32_t i = 0; i < made && base != '\0'; i++) {
        if ((caps[i].kind == KEY_TYPES || caps[i].kind == KEY_SPACE_BAR) && caps[i].base == base) {
            return (int32_t)i;
        }
    }
    return KEYBOARD_NONE;
}

int32_t keyboard_find_shift(enum shift_key shift) {
    enum key_kind wanted = shift == SHIFT_LEFT ? KEY_SHIFT_LEFT : KEY_SHIFT_RIGHT;
    make_the_board();
    for (uint32_t i = 0; i < made && shift != SHIFT_NONE; i++) {
        if (caps[i].kind == wanted) {
            return (int32_t)i;
        }
    }
    return KEYBOARD_NONE;
}

struct canvas_rect keyboard_place(const struct key_cap *key, struct canvas_rect board) {
    int32_t left = board.x + board.w * key->at / KEYBOARD_QUARTERS;
    int32_t right = board.x + board.w * (key->at + key->width) / KEYBOARD_QUARTERS;
    int32_t top = board.y + board.h * key->row / KEYBOARD_ROWS;
    int32_t foot = board.y + board.h * (key->row + 1) / KEYBOARD_ROWS;
    return (struct canvas_rect){left + 1, top + 1, right - left - 2, foot - top - 2};
}
