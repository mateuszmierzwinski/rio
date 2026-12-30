/* tail: what a tool says on its standard error while it runs, kept small:
 * its last few lines, to show when it fails, and a count of the lines that
 * only name an entry done ("x name" while extracting, "a name" while
 * packing), which is the progress. Bytes that do not print become "?", so
 * nothing an archive's names hold can reach the screen as more than text.
 * Pure. */
#ifndef RIO_ARCHIVE_TAIL_H
#define RIO_ARCHIVE_TAIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TAIL_LINES 4u
#define TAIL_LINE 120u /* bytes of a line kept; the rest of a longer one is dropped */

struct tail {
    char line[TAIL_LINES][TAIL_LINE]; /* a ring of the last lines that were not progress */
    uint32_t kept;                    /* how many were kept in all */
    char now[TAIL_LINE];              /* the line being read */
    size_t have;
    char mark;                        /* 'x' or 'a': a line starting with it and a space is progress; 0: none is */
    uint32_t counted;                 /* progress lines seen */
};

void tail_init(struct tail *t, char mark);
void tail_feed(struct tail *t, const char *bytes, size_t n);

/* The tool ended: a last line with no newline is taken too. */
void tail_end(struct tail *t);

/* The kept lines, oldest first, one a line, into `out`; how many lines. */
uint32_t tail_text(const struct tail *t, char *out, size_t room);

/* Kept line `i` of those tail_text gives (0 the oldest), or "" past them. */
const char *tail_line(const struct tail *t, uint32_t i);

#endif
