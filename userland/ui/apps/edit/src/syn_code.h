/* syn_code — the one engine that colours the programming languages, each
 * from a table: its keywords, how its comments and strings begin and end,
 * and a few switches. What a table cannot say (Markdown, HTML, CSS) has a
 * scanner of its own (syn_scan.h).
 *
 * It finds comments (to the line's end, and in blocks that run over lines),
 * strings (with backslash escapes; one not closed ends with its line unless
 * the language lets it run on: Go's and JavaScript's backticks, Python's
 * triple quotes, a shell's quotes), numbers, keywords and built-in names,
 * C's preprocessor lines, a shell's $names, and the key of a "key = value"
 * line. The state it carries is one byte of what is open and one of which
 * quote. Pure. */
#ifndef RIO_EDIT_SYN_CODE_H
#define RIO_EDIT_SYN_CODE_H

#include <stdbool.h>
#include <stdint.h>

#include "syn_scan.h"

struct syn_code_table {
    const char *const *keywords; /* in strcmp's order */
    uint32_t keyword_count;
    const char *const *types; /* built-in names, in strcmp's order */
    uint32_t type_count;
    const char *line_comment;     /* what begins a comment to the line's end, or NULL */
    char line_start_comment;      /* a second such mark that counts only as the line's first character (an .ini's ';') */
    const char *block_open;       /* a comment that runs to block_close, over lines; NULL for none */
    const char *block_close;
    const char *quotes;           /* each opens a string that the same character closes */
    const char *raw_quotes;       /* those of them inside which a backslash is only itself */
    const char *multiline_quotes; /* those of them whose string may run over lines */
    const char *word_extra;       /* what a word may hold besides letters, digits and '_' */
    bool triple_quotes;           /* three quotes open a string that runs to three more, over lines */
    bool preprocessor;            /* a line that begins with '#' is the preprocessor's */
    bool comment_after_blank;     /* line_comment counts only at the line's start or after a blank */
    bool dollar_variables;        /* $name and ${name} */
    bool keys;                    /* "key = value", "key: value" and "[section]" lines */
    bool string_keys;             /* a string before ':' is a key (JSON) */
};

extern const struct syn_code_table syn_table_c, syn_table_go, syn_table_javascript, syn_table_json, syn_table_python,
    syn_table_shell, syn_table_conf;

/* `n` bytes of a language read from its table, after lines that left `state`. */
uint32_t syn_code_scan(const struct syn_code_table *table, const char *text, uint32_t n, uint32_t state, struct syn_sink *sink);

#endif
