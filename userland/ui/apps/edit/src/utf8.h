/* utf8 — the editor's text is UTF-8, and is checked to be before it is taken
 * (a file, the clipboard): what is not is refused, never mended. Pure. */
#ifndef RIO_EDIT_UTF8_H
#define RIO_EDIT_UTF8_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UTF8_REPLACEMENT 0xfffdu

/* Whether all `n` bytes are well-formed UTF-8: no overlong form, no
 * surrogate, nothing past U+10FFFF, no sequence cut short. A NUL byte is
 * well formed (utf8_has_nul says whether one is there). */
bool utf8_valid(const char *text, size_t n);

/* Whether a NUL byte lies in the text: a binary file's mark. */
bool utf8_has_nul(const char *text, size_t n);

/* The code point at `text` (at most `n` bytes, n above 0) and how many bytes
 * it takes; U+FFFD and one byte for what is not a character. */
uint32_t utf8_decode(const char *text, size_t n, uint32_t *bytes);

/* The code point as UTF-8 into `out`: how many bytes, 0 for one that is no
 * character (a surrogate, past U+10FFFF). */
uint32_t utf8_encode(uint32_t cp, char out[4]);

/* Whether the byte is inside a character (not its first byte). */
bool utf8_is_tail(char byte);

/* The longest length up to `n` that does not end inside a character: where
 * text may be cut. */
size_t utf8_cut(const char *text, size_t n);

#endif
