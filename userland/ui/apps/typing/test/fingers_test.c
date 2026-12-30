/* fingers: the finger and the Shift of every key, colours and names. */
#include "fingers.h"

#include <string.h>

#include "check.h"

static bool typed_with(char ch, enum finger finger, enum shift_key shift, char base) {
    struct fingering f;
    return fingers_for(ch, &f) && f.finger == finger && f.shift == shift && f.base == base;
}

static void test_the_home_row(void) {
    CHECK(typed_with('a', FINGER_LEFT_LITTLE, SHIFT_NONE, 'a') && typed_with('s', FINGER_LEFT_RING, SHIFT_NONE, 's'));
    CHECK(typed_with('d', FINGER_LEFT_MIDDLE, SHIFT_NONE, 'd') && typed_with('f', FINGER_LEFT_INDEX, SHIFT_NONE, 'f'));
    CHECK(typed_with('g', FINGER_LEFT_INDEX, SHIFT_NONE, 'g') && typed_with('h', FINGER_RIGHT_INDEX, SHIFT_NONE, 'h'));
    CHECK(typed_with('j', FINGER_RIGHT_INDEX, SHIFT_NONE, 'j') && typed_with('k', FINGER_RIGHT_MIDDLE, SHIFT_NONE, 'k'));
    CHECK(typed_with('l', FINGER_RIGHT_RING, SHIFT_NONE, 'l') && typed_with(';', FINGER_RIGHT_LITTLE, SHIFT_NONE, ';'));
    CHECK(typed_with(' ', FINGER_RIGHT_THUMB, SHIFT_NONE, ' '));
}

static void test_capitals_take_the_other_hands_shift(void) {
    CHECK(typed_with('J', FINGER_RIGHT_INDEX, SHIFT_LEFT, 'j') && typed_with('F', FINGER_LEFT_INDEX, SHIFT_RIGHT, 'f'));
    CHECK(typed_with('?', FINGER_RIGHT_LITTLE, SHIFT_LEFT, '/') && typed_with('!', FINGER_LEFT_LITTLE, SHIFT_RIGHT, '1'));
    CHECK(typed_with('"', FINGER_RIGHT_LITTLE, SHIFT_LEFT, '\'') && typed_with('%', FINGER_LEFT_INDEX, SHIFT_RIGHT, '5'));
    CHECK(fingers_of_shift(SHIFT_LEFT) == FINGER_LEFT_LITTLE && fingers_of_shift(SHIFT_RIGHT) == FINGER_RIGHT_LITTLE);
}

static void test_every_printable_character_has_a_finger(void) {
    struct fingering f;
    for (int ch = 32; ch <= 126; ch++) {
        CHECK(fingers_for((char)ch, &f) && f.finger < FINGERS);
    }
}

static void test_what_no_key_types(void) {
    struct fingering f = {'x', FINGER_LEFT_RING, SHIFT_LEFT};
    CHECK(!fingers_for('\0', &f) && !fingers_for('\n', &f) && !fingers_for((char)0x7f, &f) && !fingers_for((char)0xb1, &f));
    CHECK(f.base == 'x'); /* left alone */
    CHECK(fingers_row(FINGERS_ROWS, false) == NULL && strcmp(fingers_row(2, false), "asdfghjkl;'") == 0);
    CHECK(strlen(fingers_row(0, false)) == strlen(fingers_row(0, true)));
}

static void test_colours_and_names(void) {
    struct finger_rgb index = fingers_colour(FINGER_LEFT_INDEX), other = fingers_colour(FINGER_RIGHT_INDEX);
    struct finger_rgb none = fingers_colour(FINGERS);
    CHECK(index.r != other.r || index.g != other.g || index.b != other.b);
    CHECK(none.r == 150 && strcmp(fingers_name(FINGERS), "") == 0);
    CHECK(strcmp(fingers_name(FINGER_RIGHT_THUMB), "right thumb") == 0);
    CHECK(fingers_is_left(FINGER_LEFT_THUMB) && !fingers_is_left(FINGER_RIGHT_THUMB));
}

int main(void) {
    RUN(test_the_home_row);
    RUN(test_capitals_take_the_other_hands_shift);
    RUN(test_every_printable_character_has_a_finger);
    RUN(test_what_no_key_types);
    RUN(test_colours_and_names);
    return check_failures != 0;
}
