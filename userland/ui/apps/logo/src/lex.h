/* lex: a Logo text cut into tokens: words, numbers, "quoted words, :names,
 * brackets and the signs of arithmetic. A semicolon begins a comment that
 * runs to the end of its line. Every token knows its line and whether a
 * space stands on each side of it, which is how `fd 10 - 5` (a difference)
 * is told from `setxy 10 -5` (two values).
 *
 * The text is a child's and may be anything: a token longer than
 * LEX_WORD_MAX, a byte that belongs to no token and a number that runs into
 * letters are each refused with a reason, and nothing is read past `n`.
 * Pure. */
#ifndef RIO_LOGO_LEX_H
#define RIO_LOGO_LEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LEX_WORD_MAX 32u

enum lex_kind {
    LEX_END, LEX_WORD, LEX_NUMBER, LEX_QUOTED, LEX_NAME, LEX_OPEN_LIST, LEX_CLOSE_LIST, LEX_OPEN, LEX_CLOSE,
    LEX_PLUS, LEX_MINUS, LEX_STAR, LEX_SLASH, LEX_LESS, LEX_GREATER, LEX_EQUAL,
};

enum lex_fault { LEX_FINE, LEX_WORD_TOO_LONG, LEX_STRAY_BYTE, LEX_NUMBER_WITH_LETTERS };

struct lex_token {
    uint8_t kind;               /* an enum lex_kind */
    bool space_before, space_after;
    uint16_t line;              /* from 1 */
    uint32_t at, n;             /* its letters in the text: a quoted word without its quote, a name without its colon */
    double number;
};

struct lex {
    const char *text;
    size_t n, at;
    uint16_t line;
    enum lex_fault fault;
};

void lex_begin(struct lex *l, const char *text, size_t n);

/* The next token into `*t`: LEX_END at the end of the text. False, with
 * `l->fault` and the token's line and letters set, for what is no token. */
bool lex_next(struct lex *l, struct lex_token *t);

#endif
