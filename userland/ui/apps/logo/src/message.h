/* message: a mistake (program.h) said in words a child of eight can act on:
 * what was not understood, on which line, and what to try. The words follow
 * the style the program was written in. Pure. */
#ifndef RIO_LOGO_MESSAGE_H
#define RIO_LOGO_MESSAGE_H

#include <stdbool.h>
#include <stddef.h>

#include "program.h"

#define MESSAGE_MAX 240u

/* The mistake's sentence into `out` (always ended, cut to `room`). With
 * `with_line` it begins with the line; a mistake in the editor's program
 * found while a typed line ran always says so. Nothing for LOGO_FINE. */
void message_of(const struct logo_error *e, bool with_line, char *out, size_t room);

#endif
