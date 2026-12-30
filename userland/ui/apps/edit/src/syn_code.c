#include "syn_code.h"

#include <string.h>

/* What a line leaves open: the state's low byte. With QUOTE and TRIPLE the byte above it is the quote. */
enum { CODE, BLOCK, QUOTE, TRIPLE, PREPROC };

#define QUOTE_SHIFT 8u
#define WORD_MOST 32u /* no keyword is longer: a longer word is not looked up */

struct code {
    const struct syn_code_table *t;
    const char *text;
    uint32_t n;
    struct syn_sink *sink;
    uint32_t open; /* the state the line leaves, CODE while nothing is open */
    bool preproc;  /* the line is the preprocessor's: only its comments and strings are told apart */
    bool include;  /* and names a file: <this> is a string */
};

/* The span written, and its end: where the scan goes on. */
static uint32_t span_to(struct code *c, uint32_t from, uint32_t to, uint8_t class) {
    syn_emit(c->sink, from, to, class);
    return to;
}

static uint32_t skip_blanks(const struct code *c, uint32_t at) {
    return syn_run(c->text, c->n, at, syn_is_blank);
}

static bool is_word_byte(const struct code *c, char ch) {
    return syn_is_word(ch) || syn_is_in(c->t->word_extra, ch);
}

static uint32_t word_end(const struct code *c, uint32_t at) {
    while (at < c->n && is_word_byte(c, c->text[at])) {
        at++;
    }
    return at;
}

/* Whether the `n` bytes at `word` are one of the list's names: a binary search of names in strcmp's order. */
static bool listed(const char *const *list, uint32_t count, const char *word, uint32_t n) {
    uint32_t low = 0, high = n <= WORD_MOST ? count : 0;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2u;
        int order = strncmp(list[middle], word, n);
        if (order == 0 && list[middle][n] == '\0') {
            return true;
        }
        if (order < 0) {
            low = middle + 1u;
        } else {
            high = middle;
        }
    }
    return false;
}

/* ── comments and strings ──────────────────────────────────────────────── */

/* A block comment begun at `start`, looked through from `from`: to its close, or to the line's end and left open. */
static uint32_t block_body(struct code *c, uint32_t start, uint32_t from) {
    uint32_t close = syn_find(c->text, c->n, from, c->t->block_close, false);
    if (close >= c->n) {
        c->open = BLOCK;
        return span_to(c, start, c->n, SYN_COMMENT);
    }
    return span_to(c, start, close + (uint32_t)strlen(c->t->block_close), SYN_COMMENT);
}

/* A string's class: a key when the language's keys are strings and ':' follows it, else a string. */
static uint8_t string_class(const struct code *c, uint32_t end) {
    uint32_t after = c->t->string_keys ? skip_blanks(c, end) : c->n;
    return after < c->n && c->text[after] == ':' ? SYN_KEY : SYN_STRING;
}

/* A string begun at `start`, read from `from` to the `quote` that closes it.
 * One not closed ends with the line, and is left open when its quote's
 * strings may run over lines. */
static uint32_t string_body(struct code *c, uint32_t start, uint32_t from, char quote) {
    bool escapes = !syn_is_in(c->t->raw_quotes, quote);
    uint32_t at = from, end;
    while (at < c->n && c->text[at] != quote) {
        at += escapes && c->text[at] == '\\' ? 2u : 1u;
    }
    end = at < c->n ? at + 1u : c->n;
    if (at >= c->n && syn_is_in(c->t->multiline_quotes, quote)) {
        c->open = QUOTE | ((uint32_t)(unsigned char)quote << QUOTE_SHIFT);
    }
    return span_to(c, start, end, string_class(c, end));
}

static bool is_triple(const struct code *c, uint32_t at, char quote) {
    return at + 2u < c->n && c->text[at] == quote && c->text[at + 1u] == quote && c->text[at + 2u] == quote;
}

/* A triple-quoted string begun at `start`, read from `from`: to its three quotes, or to the line's end and left open. */
static uint32_t triple_body(struct code *c, uint32_t start, uint32_t from, char quote) {
    uint32_t at = from;
    while (at < c->n && !is_triple(c, at, quote)) {
        at += c->text[at] == '\\' ? 2u : 1u;
    }
    if (at >= c->n) {
        c->open = TRIPLE | ((uint32_t)(unsigned char)quote << QUOTE_SHIFT);
        return span_to(c, start, c->n, SYN_STRING);
    }
    return span_to(c, start, at + 3u, SYN_STRING);
}

/* The character that closes a string `ch` opens: itself for a quote, '>' for the '<' of an #include; NUL when it opens none. */
static char closing_quote(const struct code *c, char ch) {
    if (syn_is_in(c->t->quotes, ch)) {
        return ch;
    }
    return c->include && ch == '<' ? '>' : '\0';
}

static bool begins_line_comment(const struct code *c, uint32_t at) {
    bool placed = !c->t->comment_after_blank || at == 0 || syn_is_blank(c->text[at - 1u]);
    return c->t->line_comment != NULL && placed && syn_starts(c->text, c->n, at, c->t->line_comment, false);
}

static bool begins_block_comment(const struct code *c, uint32_t at) {
    return c->t->block_open != NULL && c->t->block_close != NULL && syn_starts(c->text, c->n, at, c->t->block_open, false);
}

/* ── numbers, names ────────────────────────────────────────────────────── */

/* Whether the sign at `at` is an exponent's: 1e-9, 0x1p+4. */
static bool is_exponent_sign(const struct code *c, uint32_t at) {
    char ch = c->text[at], before = c->text[at - 1u];
    return (ch == '+' || ch == '-') && (before == 'e' || before == 'E' || before == 'p' || before == 'P');
}

static bool begins_number(const struct code *c, uint32_t at) {
    bool fraction = c->text[at] == '.' && at + 1u < c->n && syn_is_digit(c->text[at + 1u]);
    return syn_is_digit(c->text[at]) || fraction;
}

/* A number: its digits, letters (0x1f, 10u, 1e9), points and an exponent's sign. */
static uint32_t number(struct code *c, uint32_t at) {
    uint32_t end = at + 1u;
    while (end < c->n && (syn_is_word(c->text[end]) || c->text[end] == '.' || is_exponent_sign(c, end))) {
        end++;
    }
    return c->preproc ? end : span_to(c, at, end, SYN_NUMBER);
}

/* A word: a keyword, a built-in name, or only itself. */
static uint32_t word(struct code *c, uint32_t at) {
    uint32_t end = word_end(c, at + 1u), length = end - at;
    if (c->preproc) {
        return end;
    }
    if (listed(c->t->keywords, c->t->keyword_count, c->text + at, length)) {
        return span_to(c, at, end, SYN_KEYWORD);
    }
    return listed(c->t->types, c->t->type_count, c->text + at, length) ? span_to(c, at, end, SYN_TYPE) : end;
}

/* A shell's variable at the '$' at `at`: ${...}, $name, or one of $@ $* $# $? $$ $! $-. */
static uint32_t variable(struct code *c, uint32_t at) {
    uint32_t end = at + 1u;
    const char *brace = end < c->n && c->text[end] == '{' ? memchr(c->text + end, '}', c->n - end) : NULL;
    if (end < c->n && c->text[end] == '{') {
        end = brace != NULL ? (uint32_t)(brace - c->text) + 1u : c->n;
    } else if (end < c->n && syn_is_word(c->text[end])) {
        end = syn_run(c->text, c->n, end, syn_is_word);
    } else if (end < c->n && syn_is_in("@*#?$!-", c->text[end])) {
        end++;
    }
    return end > at + 1u ? span_to(c, at, end, SYN_VARIABLE) : end;
}

/* ── a line's start ────────────────────────────────────────────────────── */

/* The '#' at `at` begins a preprocessor line: the line's ground is the
 * preprocessor's, and after "include" a <name> is a string. Where the scan
 * goes on: after the directive's word. */
static uint32_t directive(struct code *c, uint32_t at) {
    uint32_t name = skip_blanks(c, at + 1u), end = syn_run(c->text, c->n, name, syn_is_word);
    c->preproc = true, c->sink->ground = SYN_PREPROC;
    c->include = end - name == 7u && memcmp(c->text + name, "include", 7u) == 0;
    return end;
}

static bool is_key_byte(char ch) {
    return syn_is_word(ch) || ch == '.' || ch == '-';
}

/* A settings line from its first character at `at`: "[section]", or a key
 * (after a list item's "- ") when '=' or ':' follows it. Where the scan
 * goes on: after what was found, else at `at`. */
static uint32_t key(struct code *c, uint32_t at) {
    const char *close = c->text[at] == '[' ? memchr(c->text + at, ']', c->n - at) : NULL;
    bool item = c->text[at] == '-' && at + 1u < c->n && syn_is_blank(c->text[at + 1u]);
    uint32_t start = item ? skip_blanks(c, at + 1u) : at;
    uint32_t end = syn_run(c->text, c->n, start, is_key_byte), after = skip_blanks(c, end);
    if (close != NULL) {
        return span_to(c, at, (uint32_t)(close - c->text) + 1u, SYN_TYPE);
    }
    if (end > start && after < c->n && (c->text[after] == '=' || c->text[after] == ':')) {
        return span_to(c, start, end, SYN_KEY);
    }
    return at;
}

/* Where the scan of a line that nothing was left open before begins, after what only a line's start can be. */
static uint32_t line_start(struct code *c) {
    uint32_t at = skip_blanks(c, 0);
    if (at >= c->n) {
        return at;
    }
    if (c->t->line_start_comment != '\0' && c->text[at] == c->t->line_start_comment) {
        return span_to(c, at, c->n, SYN_COMMENT);
    }
    if (c->t->preprocessor && c->text[at] == '#') {
        return directive(c, at);
    }
    return c->t->keys ? key(c, at) : at;
}

/* What the lines before left open carried on; where the scan of the rest begins. */
static uint32_t resume(struct code *c, uint32_t state) {
    char quote = (char)(state >> QUOTE_SHIFT);
    switch (state & 0xffu) {
    case BLOCK: return c->t->block_close != NULL ? block_body(c, 0, 0) : line_start(c);
    case QUOTE: return string_body(c, 0, 0, quote);
    case TRIPLE: return triple_body(c, 0, 0, quote);
    case PREPROC:
        c->preproc = true, c->sink->ground = SYN_PREPROC;
        return 0;
    default: return line_start(c);
    }
}

/* ── the line ──────────────────────────────────────────────────────────── */

/* What begins at `at`; where the scan goes on, always further. */
static uint32_t step(struct code *c, uint32_t at) {
    char ch = c->text[at], close = closing_quote(c, ch);
    if (syn_is_blank(ch)) {
        return at + 1u;
    }
    if (begins_line_comment(c, at)) {
        return span_to(c, at, c->n, SYN_COMMENT);
    }
    if (begins_block_comment(c, at)) {
        return block_body(c, at, at + (uint32_t)strlen(c->t->block_open));
    }
    if (c->t->triple_quotes && close != '\0' && is_triple(c, at, ch)) {
        return triple_body(c, at, at + 3u, ch);
    }
    if (close != '\0') {
        return string_body(c, at, at + 1u, close);
    }
    if (begins_number(c, at)) {
        return number(c, at);
    }
    if (ch == '$' && c->t->dollar_variables) {
        return variable(c, at);
    }
    return syn_is_letter(ch) || syn_is_in(c->t->word_extra, ch) ? word(c, at) : at + 1u;
}

/* The state after the line: what it left open, or a preprocessor line that a backslash carries on. */
static uint32_t state_after(const struct code *c) {
    bool carried_on = c->preproc && c->n > 0 && c->text[c->n - 1u] == '\\';
    if (c->open != CODE) {
        return c->open;
    }
    return carried_on ? PREPROC : CODE;
}

uint32_t syn_code_scan(const struct syn_code_table *table, const char *text, uint32_t n, uint32_t state, struct syn_sink *sink) {
    struct code c = {.t = table, .text = text, .n = n, .sink = sink, .open = CODE};
    uint32_t at = resume(&c, state);
    while (at < n) {
        at = step(&c, at);
    }
    return state_after(&c);
}
