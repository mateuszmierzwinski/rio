/* syntax — a line of a file coloured by its language: which of its bytes
 * are a comment, a string, a number, a keyword, a tag and so on. Colour is
 * all it gives: every language is set in one font at one size.
 *
 * A line goes in with what the lines before it left open (a block comment,
 * a string that runs over lines, a tag not yet closed, a style sheet inside
 * a page): one word, SYN_START before a text's first line. Out come the
 * spans to colour and the word for the next line. So only a changed line is
 * scanned again, and the lines after it while that word differs.
 *
 * One engine reads the programming languages from a table each
 * (syn_code.h); Markdown, HTML and CSS have a scanner of their own.
 *
 * **Every scanner is one pass over the line, whatever the line holds**: it
 * never reads past the line's end, every step takes at least one byte, and
 * a search for a closing mark is paid for by the bytes it passes. Spans
 * past the room given are left out; the state is still right. Pure. */
#ifndef RIO_EDIT_SYNTAX_H
#define RIO_EDIT_SYNTAX_H

#include <stdint.h>

#include "span.h"

enum syn_language {
    LANG_PLAIN,
    LANG_MARKDOWN,
    LANG_HTML,
    LANG_CSS,
    LANG_JAVASCRIPT,
    LANG_JSON,
    LANG_C,
    LANG_GO,
    LANG_PYTHON,
    LANG_SHELL,
    LANG_CONF,
    LANGUAGES,
};

/* What a span's bytes are: its `style`. */
enum syn_class {
    SYN_TEXT, /* nothing of note: never a span's, only a line's ground */
    SYN_COMMENT,
    SYN_STRING,
    SYN_NUMBER,
    SYN_KEYWORD,
    SYN_TYPE,      /* a type's or a built-in's name; a section's heading in a settings file */
    SYN_PREPROC,   /* C's preprocessor lines; HTML's doctype */
    SYN_VARIABLE,  /* a shell's $name */
    SYN_KEY,       /* the name before '=' or ':' */
    SYN_TAG,       /* HTML: < > / and the element's name */
    SYN_ATTRIBUTE, /* HTML: an attribute's name */
    SYN_ENTITY,    /* HTML: &amp; */
    SYN_SELECTOR,  /* CSS */
    SYN_PROPERTY,  /* CSS */
    SYN_AT_RULE,   /* CSS: @media */
    SYN_COLOUR,    /* CSS: #1a2b3c */
    SYN_HEADING,   /* Markdown from here on */
    SYN_EMPHASIS,
    SYN_STRONG,
    SYN_CODE,
    SYN_LINK,
    SYN_MARK, /* Markdown's own characters, a link's address */
    SYN_BULLET,
    SYN_QUOTE,
    SYN_CLASSES,
};

#define SYN_START 0u /* the state before a text's first line, in every language */

struct syn_line {
    uint32_t spans; /* how many were written */
    uint32_t state; /* what the line leaves open for the next */
    uint8_t ground; /* the class of its bytes that are in no span */
};

/* The line `text` (`n` bytes, without its line end) of a file in `language`
 * after lines that left `state`. Its spans go to `span`, in order and not
 * overlapping, each with a class above SYN_TEXT; what is past `room` of them
 * stays unspanned. Any state is taken: one that the language never leaves is
 * read as SYN_START. */
struct syn_line syn_scan(enum syn_language language, const char *text, uint32_t n, uint32_t state, struct span *span, uint32_t room);

/* The language's name, for the menu and the status line. */
const char *syn_language_name(enum syn_language language);

/* The language a file of this name is written in, by its ending (any case)
 * or, for a few, its whole name; LANG_PLAIN when it says nothing. */
enum syn_language syn_language_of_name(const char *path);

#endif
