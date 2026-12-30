/* adjust — brightness, contrast and saturation of rio-vlc's picture (plan
 * E4.27). VLC's own adjust filter works on pictures in memory; a film the
 * video unit decodes never is one, so the adjustment is made where the
 * picture is drawn, by the fragment shader (shaders.h), for both kinds of
 * picture. Here is the arithmetic: what a slider's value is to the shader,
 * and the shader's own sum on one colour, so that it is tested on the host.
 * Pure. */
#ifndef RIO_VLC_ADJUST_H
#define RIO_VLC_ADJUST_H

#include <stdbool.h>
#include <stdint.h>

#define ADJUST_MOST 100 /* a slider goes from -ADJUST_MOST to ADJUST_MOST; 0 leaves the picture as it is */

enum adjust_which { ADJUST_BRIGHTNESS, ADJUST_CONTRAST, ADJUST_SATURATION, ADJUST_VALUES };

struct adjust {
    int32_t value[ADJUST_VALUES];
};

/* What the shader is given (its `adjust` uniform: x, y, z). */
struct adjust_uniform {
    float brightness; /* added to every colour: -0.5 to 0.5, 0 for none */
    float contrast;   /* a colour's distance from middle grey is multiplied by it: 0 to 2, 1 for none */
    float saturation; /* a colour's distance from its own grey is multiplied by it: 0 (grey) to 3, 1 for none */
};

/* A slider's value kept within -ADJUST_MOST and ADJUST_MOST. */
int32_t adjust_clamped(int32_t value);

/* The sliders as the shader takes them; values out of range count as the nearest end. */
struct adjust_uniform adjust_uniform_of(const struct adjust *a);

/* The shader's sum on one colour (red, green, blue, each 0 to 1), in place: contrast about middle grey, then
 * brightness, then saturation about the colour's BT.709 grey, then kept within 0 and 1. */
void adjust_colour(const struct adjust_uniform *u, float rgb[3]);

#endif
