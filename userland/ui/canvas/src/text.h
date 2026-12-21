/* text — words on a canvas (plan E4.2): TrueType outlines rasterised by
 * stb_truetype (third_party/c/stb, MIT), anti-aliased, kerned, drawn over the
 * canvas in a colour. The font's bytes are the caller's and must outlive it
 * (the Go fonts, third_party/fonts/go, installed with the desktop).
 *
 * Text is UTF-8; a byte sequence that is not UTF-8 shows as U+FFFD, never
 * reads past the string's end, and never stops the rest from drawing.
 *
 * **Only the system's own fonts are loaded**: stb_truetype trusts the font,
 * and crafted fonts have made it read out of bounds (its fuzzing CVEs). A font
 * a program hands over is never given to it; a program draws its own text. */
#ifndef RIO_CANVAS_TEXT_H
#define RIO_CANVAS_TEXT_H

#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define CANVAS_GLYPH_MAX 128 /* a glyph's box, at most, in pixels a side */

struct stbtt_fontinfo;

struct canvas_font {
    struct stbtt_fontinfo *info; /* stb_truetype's, allocated (it holds pointers: aligned) */
    const uint8_t *data;
    size_t bytes;
};

/* 0, or -1 for bytes that are not a TrueType font stb_truetype can read, or no
 * memory. A loaded font is freed with canvas_font_free. */
int canvas_font_load(struct canvas_font *f, const uint8_t *ttf, size_t bytes);
void canvas_font_free(struct canvas_font *f);

/* The next code point of UTF-8 text at *s (at most `left` bytes), *s moved past
 * it: U+FFFD for an invalid, overlong, surrogate or truncated sequence (one
 * byte taken), 0 at the end. */
uint32_t canvas_utf8_next(const char **s, size_t *left);

/* How wide the text is at `px` pixels a line, in pixels. */
int32_t canvas_text_width(const struct canvas_font *f, float px, const char *utf8);

/* The text drawn with its baseline at y, starting at x; the x after it. */
int32_t canvas_text(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *utf8,
                    canvas_color color);

#endif
