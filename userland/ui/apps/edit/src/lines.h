/* lines — what the editor does to whole lines of text, as text in and text
 * out: the blanks a line begins with (the next line begins with the same),
 * lines moved in by one step or out by one, what Tab puts in, and the line
 * number typed into "Go to line". Pure. */
#ifndef RIO_EDIT_LINES_H
#define RIO_EDIT_LINES_H

#include <stdbool.h>
#include <stdint.h>

#define LINES_INDENT_WIDTH 4u  /* a step's width in spaces, and a tab's stops */
#define LINES_INDENT_KEPT 512u /* the most blanks a new line takes over from the one before */

/* How many spaces and tabs the `n` bytes begin with. */
uint32_t lines_leading_blanks(const char *text, uint32_t n);

/* What Tab puts in at character column `column` (from 0): a tab, or with
 * `spaces` the spaces up to the next stop. Into `out` (LINES_INDENT_WIDTH
 * bytes of room): how many bytes. */
uint32_t lines_tab(bool spaces, uint32_t column, char *out);

/* The lines of `text` (`n` bytes, LF between them), each that is not empty
 * begun with one more step: a tab, or with `spaces` LINES_INDENT_WIDTH
 * spaces. The caller's to free, `*out_n` bytes; NULL with no memory. */
char *lines_indented(const char *text, uint32_t n, bool spaces, uint32_t *out_n);

/* The same lines, each without one step at its start: a tab, or up to
 * LINES_INDENT_WIDTH spaces. `*first_lost`: how many bytes the first line lost. */
char *lines_unindented(const char *text, uint32_t n, uint32_t *out_n, uint32_t *first_lost);

/* The line number the `n` bytes say (digits, blanks around them allowed),
 * brought into 1 up to `lines`; 0 when they say none. */
uint32_t lines_number(const char *text, uint32_t n, uint32_t lines);

#endif
