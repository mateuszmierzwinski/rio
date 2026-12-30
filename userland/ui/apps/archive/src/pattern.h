/* pattern: an entry's name as a pattern for bsdtar, which reads the names
 * it is given, and what follows --exclude, as patterns: "*", "?" and "[..]"
 * stand for other text, a backslash takes the next byte as itself, "^" at
 * the front and "$" at the end pin a pattern to a name's start and end.
 * A name with any of those in it is therefore written with a backslash
 * before each (tried against libarchive 3.8.7's matcher, 2026-12-30). Pure. */
#ifndef RIO_ARCHIVE_PATTERN_H
#define RIO_ARCHIVE_PATTERN_H

#include <stdbool.h>
#include <stddef.h>

#include "entries.h"

#define PATTERN_MAX (2u * ENTRY_NAME_MAX + 8u) /* a name with every byte escaped, and what goes round it */

/* The pattern that is this one entry and nothing else, for --exclude:
 * "^", the name escaped, "$". Without the two pins an exclusion of "abs"
 * would also leave out "dir/abs" and "abs/x". False for an empty name or
 * too little room. */
bool pattern_exactly(const char *name, char *out, size_t room);

/* The pattern that is this entry and, for a folder, everything in it, to
 * name what is to be extracted: "./" and the name escaped. The "./" keeps a
 * name that begins with "-" from being read as an option. */
bool pattern_with_inside(const char *name, char *out, size_t room);

#endif
