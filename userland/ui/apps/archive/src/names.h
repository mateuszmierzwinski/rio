/* names: every entry's name as the archive itself has it, checked before
 * anything is extracted. The names come from
 *
 *     bsdtar -tf ARCHIVE
 *
 * one a line. This second listing is needed because the mtree one (mtree.h)
 * cannot show a hostile name: its writer tidies "/etc/x" and "../x" into
 * "./etc/x" and "./x" (seen with libarchive 3.8.7, 2026-12-30). bsdtar -t
 * prints a name's backslash doubled, a newline and its like as a backslash
 * and a letter, and other bytes that do not print as a backslash and three
 * octal digits; that is undone here, and each name goes through safe_name.
 * The first name refused is remembered, to be shown. A line too long to be
 * a name counts as refused: what cannot be checked is not extracted. Pure. */
#ifndef RIO_ARCHIVE_NAMES_H
#define RIO_ARCHIVE_NAMES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "safe.h"

#define NAMES_LINE_MAX 4608u /* a name of the longest kind with every byte escaped, and some over */
#define NAMES_SHOWN 96u      /* bytes of a refused name kept to show */

struct names {
    char line[NAMES_LINE_MAX];
    size_t have;
    bool overlong;
    uint32_t seen;          /* names read */
    bool refused;
    bool unreadable;        /* refused because the line was too long to check */
    enum safe_name why;     /* else why */
    char shown[NAMES_SHOWN]; /* the refused name, bytes that do not print as "?" */
};

void names_init(struct names *n);
void names_feed(struct names *n, const char *bytes, size_t length);
void names_end(struct names *n);

/* A line of bsdtar -t with its escapes undone, into `out`. A backslash
 * followed by nothing it knows stays a backslash. False for an escaped 0
 * byte or too little room. */
bool names_unescape(const char *text, size_t length, char *out, size_t room);

/* Why the extraction is refused, as a sentence into `out`; "" when it is not. */
void names_verdict(const struct names *n, char *out, size_t room);

#endif
