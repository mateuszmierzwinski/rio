/* status — the status line's facts as words: where the caret is, how much
 * is selected, the language, whether lines are wrapped, the line ends. Pure. */
#ifndef RIO_EDIT_STATUS_H
#define RIO_EDIT_STATUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct status_facts {
    uint32_t line, column; /* the caret's, from 1 */
    uint32_t selected;     /* characters */
    const char *language;
    bool wrap;
    const char *endings; /* "LF" or "CRLF" */
};

/* "12:5     Sel 0     Markdown     Wrap on     LF" into `out` (NUL-ended in `room` bytes, cut when it does not fit). */
void status_format(const struct status_facts *facts, char *out, size_t room);

#endif
