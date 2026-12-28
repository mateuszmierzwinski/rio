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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define CANVAS_GLYPH_MAX 128 /* a glyph's box, at most, in pixels a side */

struct stbtt_fontinfo;

struct canvas_font {
    struct stbtt_fontinfo *info; /* stb_truetype's, allocated (it holds pointers: aligned) */
    const uint8_t *data;
    size_t bytes;
    uint32_t number; /* which of the system's fonts it is, for a list (CANVAS_FONT_*): canvas_font_is says; CANVAS_FONTS until then */
};

/* The system's fonts by number: what a list's words name, and what the
 * display server loads to draw them. */
enum {
    CANVAS_FONT_GO = 0,      /* /usr/share/fonts/go/Go-Regular.ttf: the programs' */
    CANVAS_FONT_GO_BOLD = 1, /* Go-Bold.ttf */
    CANVAS_FONT_GO_MONO = 2, /* Go-Mono.ttf: the terminal's */
    CANVAS_FONT_INTER = 3,   /* /usr/share/fonts/inter/Inter-Medium.ttf: the desktop's */
    CANVAS_FONTS = 4,
};

/* 0, or -1 for bytes that are not a TrueType font stb_truetype can read, or no
 * memory. A loaded font is freed with canvas_font_free. */
int canvas_font_load(struct canvas_font *f, const uint8_t *ttf, size_t bytes);

/* Says which of the system's fonts a loaded font is, by the file it was
 * loaded from (its name without the directory): what a list's words name it
 * by. A font from any other file stays unknown, and words drawn with it are
 * not said (the list counts them dropped). True when it is one of ours. */
bool canvas_font_is(struct canvas_font *f, const char *path);
void canvas_font_free(struct canvas_font *f);

/* The next code point of UTF-8 text at *s (at most `left` bytes), *s moved past
 * it: U+FFFD for an invalid, overlong, surrogate or truncated sequence (one
 * byte taken), 0 at the end. */
uint32_t canvas_utf8_next(const char **s, size_t *left);

/* One glyph's coverage (0..255 a pixel, rows of box->w) at `px` pixels a line,
 * drawn `shift` of a pixel (0 up to 1) to the right, into `alpha`, which holds
 * CANVAS_GLYPH_MAX squared; `box` its place from the pen on the baseline.
 * False for what has nothing to draw (a space) or is larger than the box. */
bool canvas_glyph_coverage(const struct canvas_font *f, uint32_t cp, float px, float shift, uint8_t *alpha,
                           struct canvas_rect *box);

/* How far the pen moves from code point a to b (b 0: none), in pixels. */
float canvas_glyph_advance(const struct canvas_font *f, float px, uint32_t a, uint32_t b);

/* How wide the text is at `px` pixels a line, in pixels. */
int32_t canvas_text_width(const struct canvas_font *f, float px, const char *utf8);

/* The text drawn with its baseline at y, starting at x; the x after it. */
int32_t canvas_text(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px, const char *utf8,
                    canvas_color color);

/* Words on a grid: each character begins `pitch` pixels after the last,
 * whatever the font's own advances are (a terminal's cells). Returns the x
 * after the last character. A pitch of 0 or less is canvas_text. */
int32_t canvas_text_pitched(struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px,
                            int32_t pitch, const char *utf8, canvas_color color);

#endif
