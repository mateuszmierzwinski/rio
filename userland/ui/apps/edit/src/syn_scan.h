/* syn_scan — what syntax.h's scanners share: where their spans go, the
 * few questions they all ask of a byte, and each scanner's own entry. Not
 * for the editor's other parts: they ask syntax.h. Pure. */
#ifndef RIO_EDIT_SYN_SCAN_H
#define RIO_EDIT_SYN_SCAN_H

#include <stdbool.h>
#include <stdint.h>

#include "syntax.h"

/* Where a scanner's spans go. `base` is where the bytes it reads begin in
 * the line: a style sheet inside a page is scanned as text of its own. */
struct syn_sink {
    struct span *span;
    uint32_t room, count;
    uint32_t base;
    uint8_t ground; /* the line's, SYN_TEXT unless a scanner says otherwise */
};

/* Bytes `from` up to `to` of what is being read written as a span of
 * `class`, when they are any, the class is one and there is room. */
void syn_emit(struct syn_sink *sink, uint32_t from, uint32_t to, uint8_t class);

bool syn_is_blank(char c);
bool syn_is_digit(char c);
bool syn_is_hex(char c);

/* A letter, '_' or a byte of a character past ASCII; that or a digit. */
bool syn_is_letter(char c);
bool syn_is_word(char c);

/* Whether `c` is one of `set`'s characters (NULL: none; NUL is never one). */
bool syn_is_in(const char *set, char c);

/* Whether `word` stands at `at` of the text; with any_case, in any case of ASCII's letters. */
bool syn_starts(const char *text, uint32_t n, uint32_t at, const char *word, bool any_case);

/* Where `word` first stands at or after `from`; `n` when nowhere. */
uint32_t syn_find(const char *text, uint32_t n, uint32_t from, const char *word, bool any_case);

/* The first position from `at` on whose byte is not one `is` says yes to. */
uint32_t syn_run(const char *text, uint32_t n, uint32_t at, bool (*is)(char));

/* Each reads `n` bytes after lines that left `state`, writes its spans to
 * the sink and gives the state it leaves. */
uint32_t syn_markdown_scan(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink);
uint32_t syn_html_scan(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink);
uint32_t syn_css_scan(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink);

#endif
