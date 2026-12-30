/* endings — how a file's lines end. The editor keeps its text with LF alone
 * and writes a file back with the endings it was found with. Pure. */
#ifndef RIO_EDIT_ENDINGS_H
#define RIO_EDIT_ENDINGS_H

#include <stddef.h>

enum endings { ENDINGS_LF, ENDINGS_CRLF };

/* CRLF when more of the text's lines end in CR LF than in LF alone; LF
 * otherwise (a text of one line included). */
enum endings endings_detect(const char *text, size_t n);

/* Every CR LF made LF, in place: the new length. A CR with no LF after it
 * stays a character of the text. */
size_t endings_to_lf(char *text, size_t n);

/* How many bytes the text takes with every LF written as CR LF. */
size_t endings_crlf_size(const char *text, size_t n);

/* The text with every LF written as CR LF, into `out` (endings_crlf_size
 * bytes of room): how many bytes that was. */
size_t endings_from_lf(const char *text, size_t n, char *out);

/* The word the status line shows. */
const char *endings_name(enum endings e);

#endif
