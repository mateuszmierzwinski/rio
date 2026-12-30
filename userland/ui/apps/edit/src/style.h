/* style — how a piece of text is drawn: which face, how large, in which ink.
 * Markdown's structure (markdown.h) is turned into these here, and a plain
 * file has one of them for all its text. The fonts themselves and the inks'
 * colours are the window's (faces.h); this is only the choice. Pure.
 *
 * The system has no italic font, so emphasis is an ink of its own. */
#ifndef RIO_EDIT_STYLE_H
#define RIO_EDIT_STYLE_H

#include <stdbool.h>
#include <stdint.h>

#include "markdown.h"

enum style_face { FACE_REGULAR, FACE_BOLD, FACE_MONO, FACES };

enum style_ink {
    INK_TEXT,
    INK_DIM,    /* Markdown's own characters, a link's address */
    INK_EMPH,   /* emphasis, in place of italics */
    INK_LINK,   /* a link's text */
    INK_BULLET, /* a list item's marker */
    INK_CODE,   /* code, in a span or a block */
    INKS,
};

#define STYLE_SIZES 7u /* 0: body text; 1 to 6: a heading of that level */

struct style {
    uint8_t face; /* an enum style_face */
    uint8_t size; /* below STYLE_SIZES */
    uint8_t ink;  /* an enum style_ink */
    bool tinted;  /* on a tinted ground of its own: a code span */
};

/* A plain file's text: the monospaced face at body size. */
struct style style_plain(void);

/* The style of text with span style `span` (MD_* together, 0 for none) in a
 * line of Markdown. */
struct style style_of(const struct md_line *line, uint8_t span);

/* Pixels a line of the font for a style. */
float style_px(struct style s);

/* A row's height for a line of Markdown, and how far under the row's top its
 * baseline lies; with NULL, a plain file's row. */
int32_t style_row_height(const struct md_line *line);
int32_t style_baseline(const struct md_line *line);

#endif
