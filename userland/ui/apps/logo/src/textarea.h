/* textarea: the program editor's text with no window: its bytes, a caret,
 * the first line shown, and what a key does to them. The text is UTF-8,
 * its lines end with a line feed, and the caret never stands inside a
 * character. It is bounded by TEXTAREA_BYTES (what the compiler takes at
 * the most): what does not fit is not taken. Pure. */
#ifndef RIO_LOGO_TEXTAREA_H
#define RIO_LOGO_TEXTAREA_H

#include <stdbool.h>
#include <stdint.h>

#define TEXTAREA_BYTES 16384u
#define TEXTAREA_TAB "  "

struct textarea {
    char text[TEXTAREA_BYTES + 1u]; /* always ended */
    uint32_t n, caret;              /* bytes */
    uint32_t top;                   /* the first line shown */
    uint32_t column_wanted;         /* the column Up and Down try to keep */
    bool modified;                  /* changed since the text was set or said to be saved */
};

enum textarea_change { TEXTAREA_AS_IT_WAS, TEXTAREA_MOVED, TEXTAREA_CHANGED };

/* The text made these `n` bytes (cut where the room ends or a NUL stands), the caret at its beginning. */
void textarea_set(struct textarea *t, const char *text, uint32_t n);

/* Bytes put in at the caret. False, nothing changed, when not all of them fit. */
bool textarea_insert(struct textarea *t, const char *bytes, uint32_t n);

/* The character before the caret erased, or (`forward`) the one after. False when there is none. */
bool textarea_erase(struct textarea *t, bool forward);

/* What a key going down does. `rows` is how many lines are shown, for Page Up and Page Down. */
enum textarea_change textarea_key(struct textarea *t, uint32_t keysym, uint32_t rows);

/* How many lines the text has (an empty text has one). */
uint32_t textarea_lines(const struct textarea *t);

/* Where line `line` begins, and how many bytes it has without its line feed. Past the last line: the text's end, 0. */
uint32_t textarea_line_at(const struct textarea *t, uint32_t line, uint32_t *bytes);

/* The line the caret is on, and its column there, in characters. */
uint32_t textarea_caret_line(const struct textarea *t, uint32_t *column);

/* The caret put on a line at a column (in characters), as near as the text allows. */
void textarea_place(struct textarea *t, uint32_t line, uint32_t column);

/* `top` moved so that the caret's line is among the `rows` lines shown. */
void textarea_follow(struct textarea *t, uint32_t rows);

#endif
