#include "gutter.h"

#include <math.h>
#include <stdio.h>

uint32_t gutter_digits(uint32_t lines) {
    uint32_t digits = 1;
    for (uint32_t rest = lines; rest >= 10u; rest /= 10u) {
        digits++;
    }
    return digits > GUTTER_DIGITS_MIN ? digits : GUTTER_DIGITS_MIN;
}

int32_t gutter_width(uint32_t lines, float digit_width) {
    return 2 * GUTTER_PAD + (int32_t)ceilf((float)gutter_digits(lines) * digit_width);
}

uint32_t gutter_number(uint32_t index, char out[GUTTER_NUMBER]) {
    int n = snprintf(out, GUTTER_NUMBER, "%u", index + 1u);
    return n > 0 ? (uint32_t)n : 0;
}
