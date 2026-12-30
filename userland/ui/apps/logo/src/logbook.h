/* logbook: the small log under the field: what was run, what `print`
 * wrote, what went wrong. It keeps the last LOGBOOK_LINES lines, each cut
 * to LOGBOOK_BYTES; older ones are forgotten. A text of several lines is
 * kept as several. Pure. */
#ifndef RIO_LOGO_LOGBOOK_H
#define RIO_LOGO_LOGBOOK_H

#include <stdint.h>

#define LOGBOOK_LINES 64u
#define LOGBOOK_BYTES 256u

enum logbook_kind {
    LOGBOOK_RAN,     /* a line that was run */
    LOGBOOK_PRINTED, /* what the program wrote */
    LOGBOOK_ERROR,   /* a mistake */
    LOGBOOK_NOTE,    /* the program's own word: saved, stopped */
};

struct logbook_line {
    uint8_t kind;
    char text[LOGBOOK_BYTES];
};

struct logbook {
    struct logbook_line line[LOGBOOK_LINES];
    uint32_t next;  /* where the next line goes */
    uint32_t count; /* how many are kept */
    uint32_t added; /* how many were ever added: changes when there is something new to show */
};

/* A text added, one log line for each of its lines (an empty last line is none). */
void logbook_add(struct logbook *l, enum logbook_kind kind, const char *text);

/* The line added `back` lines ago (0: the newest), or NULL when there are not that many. */
const struct logbook_line *logbook_recent(const struct logbook *l, uint32_t back);

void logbook_clear(struct logbook *l);

#endif
