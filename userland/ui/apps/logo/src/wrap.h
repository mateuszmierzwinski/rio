/* wrap: a text broken into the lines that fit a width, at its spaces, for
 * the tutor's speech bubble and the help page. A line feed in the text
 * always begins a new line, and the spaces a line begins with after one are
 * kept, so that a line of code in a bubble stays indented. A word wider
 * than the width is cut where it must be. Pure: the width of text comes
 * from the font, or without one from a fixed width a character. */
#ifndef RIO_LOGO_WRAP_H
#define RIO_LOGO_WRAP_H

#include <stdint.h>

#include "text.h"

#define WRAP_FIXED 7 /* pixels a character, without a font */

struct wrap_line {
    uint32_t at, n; /* its bytes in the text */
};

/* The text's lines for `width` pixels at `px` pixels a line, into `line`
 * (at most `room`); how many. Text past the last line that fits is left out. */
uint32_t wrap_text(const struct canvas_font *font, float px, const char *text, int32_t width, struct wrap_line *line,
                   uint32_t room);

/* How wide `n` bytes of text are. */
int32_t wrap_width(const struct canvas_font *font, float px, const char *text, uint32_t n);

#endif
