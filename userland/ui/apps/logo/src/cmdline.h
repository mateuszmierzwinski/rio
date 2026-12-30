/* cmdline: the one line under the field where a command is typed and run
 * at once, and the lines typed before it, which Up and Down bring back.
 * The line holds UTF-8 and never a control character; what does not fit is
 * not taken. The history keeps the last CMDLINE_PAST lines; a line the same
 * as the one before it is kept once. Pure. */
#ifndef RIO_LOGO_CMDLINE_H
#define RIO_LOGO_CMDLINE_H

#include <stdbool.h>
#include <stdint.h>

#define CMDLINE_BYTES 200u /* with the NUL that always ends it */
#define CMDLINE_PAST 32u

struct cmdline {
    char text[CMDLINE_BYTES];
    uint32_t n, caret;
    char past[CMDLINE_PAST][CMDLINE_BYTES]; /* the oldest first */
    uint32_t pasts;
    uint32_t browsing;         /* which past line shows; `pasts` when it is the line being typed */
    char draft[CMDLINE_BYTES]; /* the line being typed, kept while a past line shows */
};

enum cmdline_change { CMDLINE_AS_IT_WAS, CMDLINE_MOVED, CMDLINE_CHANGED, CMDLINE_ENTERED };

/* The line made these words (cut to the room, and at a control character); the caret after them. */
void cmdline_set(struct cmdline *c, const char *text);

/* What a key going down does: typing, BackSpace and Delete, Left, Right,
 * Home and End, Up and Down through the history. Return says
 * CMDLINE_ENTERED when the line is not empty: the caller then takes it. */
enum cmdline_change cmdline_key(struct cmdline *c, uint32_t keysym);

/* The line handed over to be run: copied to `out` (CMDLINE_BYTES), remembered, and the line made empty. */
void cmdline_take(struct cmdline *c, char *out);

#endif
