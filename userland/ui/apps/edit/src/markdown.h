/* markdown — what of a line is Markdown's structure, so that the editor can
 * show it while the text stays as it is. Nothing is parsed into a tree and
 * nothing is rewritten: a line goes in, with what the lines before it left
 * open (a fenced code block or nothing), and out come the kind of line it is
 * and the spans of it to style.
 *
 * **Linear in the line's length, whatever the line holds.** Every search for
 * a closing mark either finds it, and the scan goes on from there, or fails
 * once for that kind of mark and is not made again in the line. So unclosed
 * marks, thousands of '*' in a row, nested brackets or a fence never closed
 * cost one pass (markdown_test times a megabyte of each).
 *
 * What is recognised, and what is not, is in the README. Pure. */
#ifndef RIO_EDIT_MARKDOWN_H
#define RIO_EDIT_MARKDOWN_H

#include <stdint.h>

enum md_kind {
    MD_PARAGRAPH, /* text, a quote's text included */
    MD_HEADING,   /* '#' up to '######' */
    MD_FENCE,     /* the line that opens or closes a fenced code block */
    MD_CODE,      /* a line inside one */
    MD_RULE,      /* --- *** ___ */
    MD_LIST,      /* an item: - * + 1. 1) */
};

/* A span's style: what is true of its bytes, together. */
enum {
    MD_MARK = 1,      /* Markdown's own characters: shown dimmed */
    MD_EMPH = 2,      /* *emphasis* _emphasis_ */
    MD_STRONG = 4,    /* **strong** __strong__ */
    MD_CODE_SPAN = 8, /* `code` */
    MD_LINK = 16,     /* a link's text */
    MD_URL = 32,      /* a link's address */
    MD_BULLET = 64,   /* a list item's marker */
};

struct md_span {
    uint32_t start, end; /* bytes of the line: start up to, not with, end */
    uint8_t style;
};

#define MD_OUTSIDE 0u /* the state before a text's first line: no block is open */

struct md_line {
    enum md_kind kind;
    uint8_t level;    /* a heading's, 1 to 6 */
    uint8_t quote;    /* how many '>' it stands behind */
    uint32_t text_at; /* where its own text begins, after the quote, heading or list marks */
    uint32_t spans;   /* how many were written */
    uint16_t state;   /* what it leaves open for the next line */
};

/* The line `text` (`n` bytes, without its line end) after lines that left
 * `state`. Its spans go to `span`, in order and not overlapping; when there
 * are more than `room` the rest of the line stays unstyled. */
struct md_line md_scan(const char *text, uint32_t n, uint16_t state, struct md_span *span, uint32_t room);

#endif
