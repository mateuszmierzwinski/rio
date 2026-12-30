/* slider — a line with a knob, lying or upright (plan E4.27): rio-vlc's
 * seek and volume lines, the equalizer's bands, the picture's adjustments.
 * Where the knob is for a value, the value a place means, whether a press
 * is the slider's, and its picture. Pure. */
#ifndef RIO_VLC_SLIDER_H
#define RIO_VLC_SLIDER_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"

#define SLIDER_REACH 10 /* how far beside the line, and past its ends, a press still means it */
#define SLIDER_ACCENT canvas_rgba(47, 127, 208, 235)
#define SLIDER_TRACK canvas_rgba(128, 128, 128, 90)

/* Lying: the line runs right from (x, y), `least` at its left. Upright: it runs down from (x, y), `most` at its
 * top. (x, y) is on the line's middle. */
struct slider {
    int32_t x, y, length;
    bool upright;
    float least, most;
};

/* How far along the line (from its left, or from its top) the knob is for `value`; values past an end are the end. */
int32_t slider_knob(const struct slider *s, float value);

/* The value a press at (x, y) asks for, between `least` and `most`. */
float slider_value_at(const struct slider *s, int32_t x, int32_t y);

/* Whether a press at (x, y) is on the slider. */
bool slider_holds(const struct slider *s, int32_t x, int32_t y);

/* The line, filled from its `least` end to the knob, and the knob (marked when `lit`). */
void slider_draw(struct canvas *to, const struct slider *s, float value, bool lit);

#endif
