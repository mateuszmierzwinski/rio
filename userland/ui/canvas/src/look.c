#include "look.h"

#define LOOK_SET 0x80000000u
#define LOOK_DARK 0x40000000u

static uint32_t now; /* 0: plain day */

uint32_t look_word(bool dark, struct theme_rgb shade) {
    return LOOK_SET | (dark ? LOOK_DARK : 0u) | (uint32_t)shade.r << 16 | (uint32_t)shade.g << 8 | shade.b;
}

bool look_take(uint32_t word) {
    uint32_t taken = (word & LOOK_SET) != 0 ? word & (LOOK_SET | LOOK_DARK | 0x00ffffffu) : 0;
    bool changed = taken != now;
    now = taken;
    return changed;
}

bool look_dark(void) {
    return (now & LOOK_DARK) != 0;
}

bool look_themed(void) {
    return now != 0;
}

canvas_color look_ink(void) {
    return look_dark() ? 0xffe9eef6u : 0xff1d2633u;
}

canvas_color look_grey(void) {
    return look_dark() ? 0xffa7b3c4u : 0xff667280u;
}

canvas_color look_glass(uint8_t alpha) {
    if (now == 0) {
        return canvas_rgba(255, 255, 255, alpha);
    }
    return canvas_rgba((uint8_t)(now >> 16), (uint8_t)(now >> 8), (uint8_t)now, alpha);
}

canvas_color look_field(uint8_t alpha) {
    return look_dark() ? canvas_rgba(255, 255, 255, (uint8_t)(alpha / 5u)) : canvas_rgba(255, 255, 255, alpha);
}
