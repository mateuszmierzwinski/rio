/* buffer — the editor's text: a gap buffer of UTF-8 bytes (lines end in LF
 * alone) and an index of where each line starts.
 *
 * The bytes lie in one block with a gap where the last change was, so typing
 * in one place moves nothing; a change somewhere else moves the bytes between
 * the two places once. The index is one entry a line, kept as the text
 * changes: a change costs the entries after it one addition each, and finding
 * a position's line is a binary search.
 *
 * Positions are byte offsets, 0 up to the length. The buffer knows nothing
 * of characters (cursor.h does); whoever changes it keeps to their
 * boundaries. Pure. */
#ifndef RIO_EDIT_BUFFER_H
#define RIO_EDIT_BUFFER_H

#include <stdbool.h>
#include <stdint.h>

#define BUFFER_BYTES_MAX (16u << 20) /* 16 MiB: the longest text held, and so the largest file opened */

/* One line of the index. The two words are the caller's (the view's: how the
 * line was laid out, and what the lines before it left open); they move with
 * their line. When a line's text changes its `laid` becomes 0 and its
 * `carry` is kept; a new line has both 0. */
struct buffer_line {
    uint32_t start;
    uint32_t laid, carry;
};

struct buffer {
    char *text;            /* `room` bytes: the text's first `gap_at`, the gap, the rest */
    uint32_t length, room; /* bytes of text; bytes of the block */
    uint32_t gap_at;
    struct buffer_line *line;
    uint32_t lines, line_room; /* always at least one line */
    uint32_t dirty_from, dirty_to; /* the lines whose text changed since buffer_clean: from up to, not with, to */
    uint32_t revision;         /* one more with every change */
};

/* A buffer holding `n` bytes of text (text may be NULL for none). False,
 * with nothing to free, when there is no memory or the text is too long. */
bool buffer_init(struct buffer *b, const char *text, uint32_t n);
void buffer_free(struct buffer *b);

/* `n` bytes put in at `at` (cut to the length). False, and nothing changed,
 * when the text would pass BUFFER_BYTES_MAX or there is no memory. */
bool buffer_insert(struct buffer *b, uint32_t at, const char *text, uint32_t n);

/* The `n` bytes at `at` taken out; what lies past the end is not counted. */
void buffer_delete(struct buffer *b, uint32_t at, uint32_t n);

/* The byte at `at`; 0 past the end. */
char buffer_byte(const struct buffer *b, uint32_t at);

/* The `n` bytes at `at` copied to `out`: how many there were to copy. */
uint32_t buffer_copy(const struct buffer *b, uint32_t at, uint32_t n, char *out);

/* The `n` bytes at `at` as one run of memory, the gap moved out of them if
 * it lay inside. Good until the next change or the next span asked for;
 * `n` is cut to what is there. */
const char *buffer_span(struct buffer *b, uint32_t at, uint32_t *n);

/* The line a position is in; where a line starts, and where it ends (before
 * its LF, or at the text's end). A line past the last is the last. */
uint32_t buffer_line_of(const struct buffer *b, uint32_t at);
uint32_t buffer_line_start(const struct buffer *b, uint32_t line);
uint32_t buffer_line_end(const struct buffer *b, uint32_t line);

/* Every line counted as changed (a new width, another way of showing). */
void buffer_dirty_all(struct buffer *b);

/* The changed lines have been seen to. */
void buffer_clean(struct buffer *b);

#endif
