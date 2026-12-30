#include "clex.h"

#include <string.h>

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_' || (unsigned char)c >= 0x80u;
}

static char peek(const struct clex *l, size_t ahead) {
    return l->at + ahead < l->n ? l->text[l->at + ahead] : '\0';
}

/* One byte passed, a line end counted. */
static void pass(struct clex *l) {
    l->line += l->text[l->at] == '\n' && l->line < UINT16_MAX ? 1u : 0u;
    l->at++;
}

static void pass_line(struct clex *l) {
    while (l->at < l->n && l->text[l->at] != '\n') {
        l->at++;
    }
}

/* A comment between slash-star and star-slash passed. False when the text ends inside it. */
static bool pass_long_comment(struct clex *l) {
    for (l->at += 2; l->at < l->n; pass(l)) {
        if (l->text[l->at] == '*' && peek(l, 1) == '/') {
            l->at += 2;
            return true;
        }
    }
    l->fault = CLEX_OPEN_COMMENT;
    return false;
}

/* Whether only spaces stand between the line's beginning and here. */
static bool begins_its_line(const struct clex *l) {
    size_t at = l->at;
    while (at > 0 && (l->text[at - 1u] == ' ' || l->text[at - 1u] == '\t')) {
        at--;
    }
    return at == 0 || l->text[at - 1u] == '\n';
}

/* Spaces, comments and `#` lines passed. False for a comment never closed. */
static bool skip_blank(struct clex *l) {
    while (l->at < l->n) {
        char c = l->text[l->at];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            pass(l);
        } else if ((c == '/' && peek(l, 1) == '/') || (c == '#' && begins_its_line(l))) {
            pass_line(l);
        } else if (c == '/' && peek(l, 1) == '*') {
            if (!pass_long_comment(l)) {
                return false;
            }
        } else {
            break;
        }
    }
    return true;
}

static bool take_name(struct clex *l, struct clex_token *t) {
    t->kind = C_NAME;
    while (l->at < l->n && is_letter(l->text[l->at])) {
        l->at++;
    }
    t->n = (uint32_t)(l->at - t->at);
    if (t->n > LEX_WORD_MAX) {
        l->fault = CLEX_WORD_TOO_LONG;
        t->n = LEX_WORD_MAX;
        return false;
    }
    return true;
}

static bool take_number(struct clex *l, struct clex_token *t) {
    double value = 0.0, place = 0.1;
    t->kind = C_NUMBER, t->whole = true;
    for (; is_digit(peek(l, 0)) || (t->whole && peek(l, 0) == '.' && is_digit(peek(l, 1))); l->at++) {
        char c = l->text[l->at];
        if (c == '.') {
            t->whole = false;
        } else if (!t->whole) {
            value += (c - '0') * place, place /= 10.0;
        } else {
            value = value * 10.0 + (c - '0');
        }
    }
    t->number = value;
    if (is_letter(peek(l, 0))) {
        (void)take_name(l, t);
        t->kind = C_NUMBER;
        l->fault = CLEX_NUMBER_WITH_LETTERS;
        return false;
    }
    t->n = (uint32_t)(l->at - t->at);
    return true;
}

/* A "string": its letters are what stands between the quotes, on one line. */
static bool take_string(struct clex *l, struct clex_token *t) {
    t->kind = C_STRING;
    t->at = (uint32_t)++l->at;
    while (l->at < l->n && l->text[l->at] != '"' && l->text[l->at] != '\n') {
        l->at++;
    }
    t->n = (uint32_t)(l->at - t->at);
    if (l->at >= l->n || l->text[l->at] != '"' || t->n > CLEX_STRING_MAX) {
        l->fault = CLEX_OPEN_STRING;
        t->n = t->n > LEX_WORD_MAX ? LEX_WORD_MAX : t->n;
        return false;
    }
    l->at++;
    return true;
}

struct sign {
    const char *letters;
    uint8_t kind;
};

/* Longer signs first, so that `<=` is not read as `<` and `=`. */
static const struct sign signs[] = {
    {"+=", C_ADD_ASSIGN}, {"-=", C_SUB_ASSIGN}, {"*=", C_MUL_ASSIGN}, {"/=", C_DIV_ASSIGN}, {"++", C_INCREMENT},
    {"--", C_DECREMENT}, {"||", C_OR}, {"&&", C_AND}, {"==", C_EQUAL}, {"!=", C_NOT_EQUAL}, {"<=", C_LESS_EQUAL},
    {">=", C_GREATER_EQUAL}, {"(", C_OPEN}, {")", C_CLOSE}, {"{", C_OPEN_BLOCK}, {"}", C_CLOSE_BLOCK},
    {";", C_SEMICOLON}, {",", C_COMMA}, {"=", C_ASSIGN}, {"<", C_LESS}, {">", C_GREATER}, {"+", C_PLUS},
    {"-", C_MINUS}, {"*", C_STAR}, {"/", C_SLASH}, {"%", C_PERCENT}, {"!", C_NOT}, {"[", C_OTHER}, {"]", C_OTHER},
    {"&", C_OTHER}, {"|", C_OTHER}, {".", C_OTHER}, {":", C_OTHER}, {"?", C_OTHER}, {"'", C_OTHER},
};

static bool take_sign(struct clex *l, struct clex_token *t) {
    for (uint32_t i = 0; i < sizeof signs / sizeof signs[0]; i++) {
        size_t n = strlen(signs[i].letters);
        if (l->at + n <= l->n && memcmp(l->text + l->at, signs[i].letters, n) == 0) {
            t->kind = signs[i].kind, t->n = (uint32_t)n;
            l->at += n;
            return true;
        }
    }
    t->n = 1;
    l->at++;
    l->fault = CLEX_STRAY_BYTE;
    return false;
}

void clex_begin(struct clex *l, const char *text, size_t n) {
    *l = (struct clex){.text = text, .n = n, .line = 1};
}

bool clex_next(struct clex *l, struct clex_token *t) {
    bool blank = skip_blank(l);
    char c = peek(l, 0);
    *t = (struct clex_token){.kind = C_END, .line = l->line, .at = (uint32_t)l->at};
    if (!blank || l->at >= l->n) {
        return blank;
    }
    if (is_digit(c) || (c == '.' && is_digit(peek(l, 1)))) {
        return take_number(l, t);
    }
    if (is_letter(c)) {
        return take_name(l, t);
    }
    return c == '"' ? take_string(l, t) : take_sign(l, t);
}
