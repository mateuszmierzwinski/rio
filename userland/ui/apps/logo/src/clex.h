/* clex: a text in the C-like style cut into tokens: names, numbers,
 * "strings", and the signs C writes its programs with. `//` comments run to
 * the end of the line, comments between slash-star and star-slash may span
 * lines, and a line that begins with `#` (an #include copied from a real C
 * program) is passed over without a word.
 *
 * As lex.h for classic Logo: the text is a child's, every token is bounded,
 * what is no token is refused with a reason, nothing is read past `n`. Pure. */
#ifndef RIO_LOGO_CLEX_H
#define RIO_LOGO_CLEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lex.h"

#define CLEX_STRING_MAX 200u

enum clex_kind {
    C_END, C_NAME, C_NUMBER, C_STRING,
    C_OPEN, C_CLOSE, C_OPEN_BLOCK, C_CLOSE_BLOCK, C_SEMICOLON, C_COMMA,
    C_ASSIGN, C_ADD_ASSIGN, C_SUB_ASSIGN, C_MUL_ASSIGN, C_DIV_ASSIGN, C_INCREMENT, C_DECREMENT,
    C_OR, C_AND, C_EQUAL, C_NOT_EQUAL, C_LESS, C_LESS_EQUAL, C_GREATER, C_GREATER_EQUAL,
    C_PLUS, C_MINUS, C_STAR, C_SLASH, C_PERCENT, C_NOT,
    C_OTHER, /* a sign of real C that this style has no use for: [ ] & | . : ? */
};

enum clex_fault { CLEX_FINE, CLEX_WORD_TOO_LONG, CLEX_STRAY_BYTE, CLEX_NUMBER_WITH_LETTERS, CLEX_OPEN_STRING, CLEX_OPEN_COMMENT };

struct clex_token {
    uint8_t kind;   /* an enum clex_kind */
    bool whole;     /* a number written without a point */
    uint16_t line;  /* from 1 */
    uint32_t at, n; /* its letters in the text: a string without its quotes */
    double number;
};

struct clex {
    const char *text;
    size_t n, at;
    uint16_t line;
    enum clex_fault fault;
};

void clex_begin(struct clex *l, const char *text, size_t n);

/* The next token into `*t`: C_END at the end of the text. False, with
 * `l->fault` and the token's line and letters set, for what is no token. */
bool clex_next(struct clex *l, struct clex_token *t);

#endif
