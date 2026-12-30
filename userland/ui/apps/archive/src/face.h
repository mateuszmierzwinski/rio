/* face: what both of rio-archive's windows draw alike: a button, words cut
 * to the room they have, and the sheet that shows work running, a question
 * or the last words of a piece of work, with its buttons. */
#ifndef RIO_ARCHIVE_FACE_H
#define RIO_ARCHIVE_FACE_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "flow.h"
#include "text.h"

#define FACE_PX 13.0f

struct face {
    struct canvas *canvas;
    const struct canvas_font *font;
};

/* A button's plate and its words; fainter when it does nothing now. */
void face_button(const struct face *f, struct canvas_rect at, const char *label, bool live);

/* The text from x on the baseline y, cut with "..." to `width` pixels. */
void face_text(const struct face *f, int32_t x, int32_t y, int32_t width, const char *text, canvas_color colour);

/* The same, ending at the right edge of the room. */
void face_text_right(const struct face *f, int32_t x, int32_t y, int32_t width, const char *text, canvas_color colour);

/* The sheet for the flow as it stands: the progress line while a tool
 * runs, else what the flow says, and under it Cancel, the two answers to a
 * question, or the one button that puts the sheet away. `small`: the sheet
 * is the whole of a small window, and that button closes it. */
void face_sheet(const struct face *f, struct canvas_rect sheet, const struct flow *flow, bool small);

/* A press at (x, y) with the sheet showing: Cancel ends the tool, an
 * answer goes to the flow. True when the press put the sheet away. */
bool face_sheet_press(struct flow *flow, struct canvas_rect sheet, int32_t x, int32_t y);

#endif
