/* mtree: bsdtar's listing of an archive read into entries. The listing is
 * made by
 *
 *     bsdtar -cf - --format=mtree --options=!all,type,size,time,link @ARCHIVE
 *
 * and is text: a first line "#mtree", then one entry a line,
 *
 *     ./dir\040one/a.txt time=1798642324.0 type=file size=6
 *     ./abs time=1798642324.0 type=link link=/etc/passwd
 *
 * A name's spaces, newlines, backslashes and bytes that do not print are
 * written as a backslash and three octal digits. The writer puts "./"
 * before every name; it is taken off here.
 *
 * The listing is another program's output about a file from anywhere, so
 * nothing in it is trusted: a line longer than MTREE_LINE_MAX is dropped
 * whole, a name or target of ENTRY_NAME_MAX bytes or more is refused, a
 * number that does not fit is refused, a keyword that is not known is
 * skipped, and text that does not begin with "#mtree" gives no entries at
 * all. Pure: the bytes come in pieces of any size (a pipe's). */
#ifndef RIO_ARCHIVE_MTREE_H
#define RIO_ARCHIVE_MTREE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "entries.h"

#define MTREE_LINE_MAX 8192u /* a line's bytes: two escaped names of the longest kind, and the keywords */

enum mtree_state { MTREE_NEW = 0, MTREE_READING = 1, MTREE_NOT_MTREE = 2 };

struct mtree {
    char line[MTREE_LINE_MAX];
    size_t have;
    bool overlong;         /* the line being read passed the bound: dropped up to its end */
    enum mtree_state state;
    uint32_t refused;      /* lines that were no entry: overlong, a bad escape, a bad number, no name */
};

void mtree_init(struct mtree *m);

/* The next `n` bytes of the listing; every whole line in them becomes an entry of `out`, or is refused or skipped. */
void mtree_feed(struct mtree *m, const char *bytes, size_t n, struct entries *out);

/* The listing ended: a last line with no newline after it is read too. */
void mtree_end(struct mtree *m, struct entries *out);

/* A word of the listing with its escapes undone, into `out` (`room` bytes,
 * ended by a 0). False for a backslash not followed by three octal digits,
 * an escaped 0 byte, a value past 255, or too little room. */
bool mtree_unescape(const char *word, size_t length, char *out, size_t room);

/* One line (no newline, `length` bytes) read into `fields`, its name and
 * target into the two buffers of ENTRY_NAME_MAX bytes. False for a line
 * that is no entry: a comment, a blank, a "/set", or one that is refused. */
bool mtree_line(const char *line, size_t length, struct entry_fields *fields, char *name, char *link);

#endif
