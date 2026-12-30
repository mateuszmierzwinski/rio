#include "fingers.h"

#include <stddef.h>
#include <string.h>

static const char *const plain[FINGERS_ROWS] = {"`1234567890-=", "qwertyuiop[]\\", "asdfghjkl;'", "zxcvbnm,./"};
static const char *const shifted[FINGERS_ROWS] = {"~!@#$%^&*()_+", "QWERTYUIOP{}|", "ASDFGHJKL:\"", "ZXCVBNM<>?"};
/* The finger of each key above, as its number in enum finger. */
static const char *const finger_of[FINGERS_ROWS] = {"0012336678999", "0123366789999", "01233667899", "0123366789"};

const char *fingers_row(uint32_t row, bool with_shift) {
    if (row >= FINGERS_ROWS) {
        return NULL;
    }
    return with_shift ? shifted[row] : plain[row];
}

bool fingers_is_left(enum finger finger) {
    return finger <= FINGER_LEFT_THUMB;
}

enum finger fingers_of_shift(enum shift_key shift) {
    return shift == SHIFT_LEFT ? FINGER_LEFT_LITTLE : FINGER_RIGHT_LITTLE;
}

/* The key at `column` of `row`, typed with Shift or without. */
static struct fingering fingering_at(uint32_t row, size_t column, bool with_shift) {
    struct fingering f = {plain[row][column], (enum finger)(finger_of[row][column] - '0'), SHIFT_NONE};
    if (with_shift) {
        f.shift = fingers_is_left(f.finger) ? SHIFT_RIGHT : SHIFT_LEFT;
    }
    return f;
}

/* Where `ch` stands in a row's characters, or -1. The end of the text is no character of it. */
static int32_t column_of(const char *row, char ch) {
    const char *at = ch != '\0' ? strchr(row, ch) : NULL;
    return at != NULL ? (int32_t)(at - row) : -1;
}

bool fingers_for(char ch, struct fingering *out) {
    if (ch == ' ') {
        *out = (struct fingering){' ', FINGER_RIGHT_THUMB, SHIFT_NONE};
        return true;
    }
    for (uint32_t row = 0; row < FINGERS_ROWS; row++) {
        int32_t low = column_of(plain[row], ch), high = column_of(shifted[row], ch);
        if (low >= 0 || high >= 0) {
            *out = fingering_at(row, (size_t)(low >= 0 ? low : high), low < 0);
            return true;
        }
    }
    return false;
}

struct finger_rgb fingers_colour(enum finger finger) {
    static const struct finger_rgb colour[FINGERS] = {
        [FINGER_LEFT_LITTLE] = {226, 92, 110},  [FINGER_LEFT_RING] = {240, 150, 60},   [FINGER_LEFT_MIDDLE] = {226, 190, 40},
        [FINGER_LEFT_INDEX] = {96, 186, 92},    [FINGER_LEFT_THUMB] = {140, 146, 166}, [FINGER_RIGHT_THUMB] = {140, 146, 166},
        [FINGER_RIGHT_INDEX] = {52, 178, 190},  [FINGER_RIGHT_MIDDLE] = {74, 132, 232}, [FINGER_RIGHT_RING] = {146, 110, 226},
        [FINGER_RIGHT_LITTLE] = {214, 104, 196},
    };
    static const struct finger_rgb grey = {150, 154, 164};
    return finger < FINGERS ? colour[finger] : grey;
}

const char *fingers_name(enum finger finger) {
    static const char *const name[FINGERS] = {
        "left little finger", "left ring finger", "left middle finger", "left index finger", "left thumb",
        "right thumb", "right index finger", "right middle finger", "right ring finger", "right little finger",
    };
    return finger < FINGERS ? name[finger] : "";
}
