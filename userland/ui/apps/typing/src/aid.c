#include "aid.h"

#include <stddef.h>

struct aid aid_none(void) {
    return (struct aid){{{0, 0}}, false, false, 0};
}

void aid_add(struct aid *aid, char ch) {
    struct fingering f;
    if (!fingers_for(ch, &f)) {
        return;
    }
    keyset_add(&aid->keys, f.base);
    aid->fingers |= 1u << f.finger;
    if (f.shift != SHIFT_NONE) {
        aid->shift_left = aid->shift_left || f.shift == SHIFT_LEFT;
        aid->shift_right = aid->shift_right || f.shift == SHIFT_RIGHT;
        aid->fingers |= 1u << fingers_of_shift(f.shift);
    }
}

struct aid aid_for_text(const char *text) {
    struct aid aid = aid_none();
    for (size_t i = 0; text != NULL && text[i] != '\0'; i++) {
        aid_add(&aid, text[i]);
    }
    return aid;
}

bool aid_lights_finger(const struct aid *aid, enum finger finger) {
    return finger < FINGERS && (aid->fingers & (1u << finger)) != 0;
}
