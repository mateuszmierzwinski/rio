/* cursor — where a caret may stand in a buffer and how it steps: by
 * character (never inside a multi-byte one), by word, and what word lies at
 * a position. Pure. */
#ifndef RIO_EDIT_CURSOR_H
#define RIO_EDIT_CURSOR_H

#include <stdint.h>

#include "buffer.h"

/* The position itself when it is a character's first byte or the end; else
 * the first byte of the character it is inside. */
uint32_t cursor_snap(const struct buffer *b, uint32_t at);

/* One character on or back; the end and the start stay where they are. */
uint32_t cursor_next(const struct buffer *b, uint32_t at);
uint32_t cursor_prev(const struct buffer *b, uint32_t at);

/* The end of the word at or after the position; the start of the word at or
 * before it. A word is letters, digits, '_' and every character past ASCII. */
uint32_t cursor_word_right(const struct buffer *b, uint32_t at);
uint32_t cursor_word_left(const struct buffer *b, uint32_t at);

/* What a double click at `at` takes: the word there, or the run of blanks
 * there, or the one other character; nothing (from equal to to) at a line's end. */
void cursor_word_at(const struct buffer *b, uint32_t at, uint32_t *from, uint32_t *to);

/* How many characters lie between the start of the position's line and it. */
uint32_t cursor_column(const struct buffer *b, uint32_t at);

/* How many characters lie between two positions (`from` up to `to`). */
uint32_t cursor_characters(const struct buffer *b, uint32_t from, uint32_t to);

#endif
