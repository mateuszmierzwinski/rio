/* view: the tutor's screens drawn on a canvas from what app.h holds: the
 * lesson list, a lesson's explanation, a drill with the text, the live
 * figures, the keyboard and the hands, the result card with its confetti,
 * the choice of a practice or a test, and the learner screen. Nothing is
 * kept between two calls and nothing is allocated. */
#ifndef RIO_TYPING_VIEW_H
#define RIO_TYPING_VIEW_H

#include <stdint.h>

#include "app.h"
#include "art.h"
#include "canvas.h"

/* The screen that shows, drawn under LAYOUT_TOP as things stand at `now_ms`. */
void view_draw(struct canvas *c, const struct art_fonts *fonts, const struct app *a, int64_t now_ms);

#endif
