/* look — whether things are drawn light or dark just now, and in what shade
 * of glass (the live themes: theme.h). The desktop sets it and passes it to
 * every program as one word; each side keeps it here and draws with the
 * colours below, so that text is dark on light glass by day and light on
 * dark glass at night.
 *
 * Before anything set it the look is plain day: white glass, dark ink. */
#ifndef RIO_CANVAS_LOOK_H
#define RIO_CANVAS_LOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "theme.h"

/* A look as a word for the wire: 0 is plain day; else its top bit is set,
 * the next says dark, the low 24 bits are the shade (red, green, blue). */
uint32_t look_word(bool dark, struct theme_rgb shade);

/* The look taken from a word (any word is a look). True when it changed
 * what is drawn. */
bool look_take(uint32_t word);

bool look_dark(void);

/* Whether a look was set at all: false in plain day, which draws exactly as
 * it did before there were looks. */
bool look_themed(void);

canvas_color look_ink(void);  /* text */
canvas_color look_grey(void); /* lesser text */

/* The glass's tint at an opacity: what plain day draws white. */
canvas_color look_glass(uint8_t alpha);

/* A field on the glass (a box, a button, a plate) at an opacity: white by
 * day; on dark glass a faint lightening, so it shows without glaring. */
canvas_color look_field(uint8_t alpha);

#endif
