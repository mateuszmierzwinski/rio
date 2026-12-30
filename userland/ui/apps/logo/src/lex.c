#include "lex.h"

#include <string.h>

static bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

/* A byte a word may hold: letters of any alphabet, digits, and the marks Logo names use. */
static bool is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_' || c == '.' || c == '?' ||
           (unsigned char)c >= 0x80u;
}

static char peek(const struct lex *l, size_t ahead) {
    return l->at + ahead < l->n ? l->text[l->at + ahead] : '\0';
}

/* Spaces, line ends and comments passed over, the lines counted. */
static void skip_blank(struct lex *l) {
    while (l->at < l->n && (is_space(l->text[l->at]) || l->text[l->at] == ';')) {
        if (l->text[l->at] == ';') {
            while (l->at < l->n && l->text[l->at] != '\n') {
                l->at++;
            }
            continue;
        }
        l->line += l->text[l->at] == '\n' && l->line < UINT16_MAX ? 1u : 0u;
        l->at++;
    }
}

/* The run of word letters from here on taken as the token's letters. False when it is too long. */
static bool take_letters(struct lex *l, struct lex_token *t) {
    t->at = (uint32_t)l->at;
    while (l->at < l->n && is_letter(l->text[l->at])) {
        l->at++;
    }
    t->n = (uint32_t)(l->at - t->at);
    if (t->n > LEX_WORD_MAX) {
        l->fault = LEX_WORD_TOO_LONG;
        t->n = LEX_WORD_MAX;
        return false;
    }
    return true;
}

/* Digits with at most one point in them. False when letters follow at once (12abc). */
static bool take_number(struct lex *l, struct lex_token *t) {
    double value = 0.0, place = 0.1;
    bool point = false;
    t->at = (uint32_t)l->at;
    for (; is_digit(peek(l, 0)) || (!point && peek(l, 0) == '.' && is_digit(peek(l, 1))); l->at++) {
        char c = l->text[l->at];
        if (c == '.') {
            point = true;
        } else if (point) {
            value += (c - '0') * place, place /= 10.0;
        } else {
            value = value * 10.0 + (c - '0');
        }
    }
    t->kind = LEX_NUMBER, t->number = value;
    if (is_letter(peek(l, 0))) {
        (void)take_letters(l, t);
        t->n = (uint32_t)(l->at - t->at) > LEX_WORD_MAX ? LEX_WORD_MAX : (uint32_t)(l->at - t->at);
        l->fault = LEX_NUMBER_WITH_LETTERS;
        return false;
    }
    t->n = (uint32_t)(l->at - t->at);
    return true;
}

/* A sign of one byte as its kind, or LEX_END for a byte that is none. */
static enum lex_kind sign_of(char c) {
    static const char signs[] = "[]()+-*/<>=";
    static const uint8_t kinds[] = {LEX_OPEN_LIST, LEX_CLOSE_LIST, LEX_OPEN, LEX_CLOSE, LEX_PLUS, LEX_MINUS,
                                    LEX_STAR, LEX_SLASH, LEX_LESS, LEX_GREATER, LEX_EQUAL};
    const char *found = c != '\0' ? strchr(signs, c) : NULL;
    return found != NULL ? (enum lex_kind)kinds[found - signs] : LEX_END;
}

/* A "word or a :name: the mark passed, the letters after it taken. */
static bool take_marked(struct lex *l, struct lex_token *t, enum lex_kind kind) {
    t->kind = (uint8_t)kind;
    l->at++;
    return take_letters(l, t);
}

/* The token that begins at the byte the lexer stands on. */
static bool take_token(struct lex *l, struct lex_token *t) {
    char c = l->text[l->at];
    if (c == '"') {
        return take_marked(l, t, LEX_QUOTED);
    }
    if (c == ':') {
        return take_marked(l, t, LEX_NAME);
    }
    if (is_digit(c) || (c == '.' && is_digit(peek(l, 1)))) {
        return take_number(l, t);
    }
    if (is_letter(c)) {
        t->kind = LEX_WORD;
        return take_letters(l, t);
    }
    t->at = (uint32_t)l->at, t->n = 1;
    t->kind = (uint8_t)sign_of(c);
    l->at++;
    l->fault = t->kind == LEX_END ? LEX_STRAY_BYTE : LEX_FINE;
    return t->kind != LEX_END;
}

void lex_begin(struct lex *l, const char *text, size_t n) {
    *l = (struct lex){.text = text, .n = n, .line = 1};
}

bool lex_next(struct lex *l, struct lex_token *t) {
    size_t before = l->at;
    bool taken;
    skip_blank(l);
    *t = (struct lex_token){.kind = LEX_END, .line = l->line, .at = (uint32_t)l->at};
    t->space_before = l->at > before || before == 0;
    if (l->at >= l->n) {
        t->space_after = true;
        return true;
    }
    taken = take_token(l, t);
    t->space_after = l->at >= l->n || is_space(l->text[l->at]) || l->text[l->at] == ';';
    return taken;
}
