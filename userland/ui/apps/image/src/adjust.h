/* adjust — a layer's colours changed (plan E5.3, the Colours menu), with no
 * window: brightness and contrast, hue and saturation, inverting, taking
 * the colour out, and levels. Each works on straight pixels, leaves alpha
 * alone, and changes only what the selection covers. Pure.
 *
 * **Settings that ask for nothing change nothing, exactly**: brightness and
 * contrast 0, hue, saturation and lightness 0, levels of black 0, white 255
 * and gamma 1.00 give every pixel back as it was. Past their ends the
 * settings are taken as the ends, and every channel stays within 0..255. */
#ifndef RIO_IMAGE_ADJUST_H
#define RIO_IMAGE_ADJUST_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "select.h"

#define ADJUST_VALUES 3u

enum adjust_kind {
    ADJUST_BRIGHTNESS_CONTRAST, /* brightness -100..100, contrast -100..100 */
    ADJUST_HUE_SATURATION,      /* hue -180..180 degrees, saturation -100..100, lightness -100..100 */
    ADJUST_INVERT,
    ADJUST_DESATURATE,
    ADJUST_LEVELS,              /* black point 0..254, white point 1..255, gamma 10..500 hundredths */
    ADJUSTS
};

struct adjust {
    uint32_t kind;
    int32_t value[ADJUST_VALUES];
};

/* One of an adjustment's settings as a dialog shows it. */
struct adjust_setting {
    const char *label;
    int32_t least, most, start; /* `start` asks for nothing */
};

/* An adjustment's name ("Levels"), and its settings (*count of them; none for inverting and desaturating). */
const char *adjust_name(uint32_t kind);
const struct adjust_setting *adjust_settings(uint32_t kind, uint32_t *count);

/* An adjustment made ready to be used on many pixels: the table each of the
 * three colour channels goes through, and the hue's own numbers. */
struct adjust_plan {
    uint32_t kind;
    uint8_t table[256];
    float turn, saturation, lightness; /* hue as a share of the circle; the others -1..1 */
    bool nothing;                      /* the settings ask for nothing */
};

struct adjust_plan adjust_plan_of(const struct adjust *a);

/* One straight pixel adjusted; its alpha is kept. */
uint32_t adjust_pixel(const struct adjust_plan *plan, uint32_t pixel);

/* The layer's pixels in `r` made from `before` (both `width` wide, `r`
 * inside them): adjusted where the selection covers, as they were elsewhere. */
void adjust_apply(uint32_t *px, const uint32_t *before, int32_t width, const struct selection *selection,
                  struct canvas_rect r, const struct adjust *a);

#endif
