#include "markdown.h"

#include <stdbool.h>
#include <string.h>

#define NONE UINT32_MAX
#define TICKS_MAX 8u       /* the longest run of backticks that opens a code span */
#define FENCE_TILDE 0x100u /* the state's bit for a fence of '~'; its low byte is the fence's length */

/* The marks that are opened and closed: emphasis by character and length, and a link's text. */
enum pair { STAR_1, STAR_2, STAR_3, LINE_1, LINE_2, LINE_3, LINK, PAIRS };

static const uint8_t style_of_pair[PAIRS] = {MD_EMPH, MD_STRONG, MD_EMPH | MD_STRONG, MD_EMPH, MD_STRONG, MD_EMPH | MD_STRONG, MD_LINK};

struct scan {
    const char *text;
    uint32_t n;
    struct md_span *span;
    uint32_t room, spans;
    uint32_t piece;            /* where the text not yet written as a span begins */
    uint32_t close_at[PAIRS];  /* where each open pair's closing mark is, or NONE */
    bool none_after[PAIRS];    /* a search for this pair's closing mark failed: there is none further on */
    bool no_ticks[TICKS_MAX + 1u]; /* the same for a code span's closing run, by its length */
    uint32_t link_end;         /* the ')' of the link that is open */
};

static bool is_blank(char c) {
    return c == ' ' || c == '\t';
}

static bool is_word(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (unsigned char)c >= 0x80u;
}

static bool is_punctuation(char c) {
    return c > ' ' && c < 0x7f && !is_word(c);
}

/* How many of `c` stand in a row at `at`. */
static uint32_t run(const struct scan *s, uint32_t at, char c) {
    uint32_t end = at;
    while (end < s->n && s->text[end] == c) {
        end++;
    }
    return end - at;
}

static uint32_t skip_blanks(const struct scan *s, uint32_t at) {
    while (at < s->n && is_blank(s->text[at])) {
        at++;
    }
    return at;
}

/* The style of text between the marks that are open now. */
static uint8_t style_now(const struct scan *s) {
    uint8_t style = 0;
    for (int p = 0; p < PAIRS; p++) {
        style |= s->close_at[p] != NONE ? style_of_pair[p] : 0;
    }
    return style;
}

/* Bytes `from` up to `to` written as a span, when they have a style and there is room. */
static void emit(struct scan *s, uint32_t from, uint32_t to, uint8_t style) {
    if (from < to && style != 0 && s->spans < s->room) {
        s->span[s->spans++] = (struct md_span){from, to, style};
    }
}

/* The text gathered up to `at` written in the style that held for it. */
static void flush(struct scan *s, uint32_t at) {
    emit(s, s->piece, at, style_now(s));
    s->piece = at;
}

/* A mark of Markdown's own at `from` up to `to`: what came before it is written, then the mark, dimmed. */
static void mark(struct scan *s, uint32_t from, uint32_t to) {
    flush(s, from);
    emit(s, from, to, MD_MARK);
    s->piece = to;
}

/* Pairs whose closing mark lay in text that was passed over (inside a code span) are closed there. */
static void close_the_passed(struct scan *s, uint32_t upto) {
    for (int p = 0; p < PAIRS; p++) {
        if (s->close_at[p] != NONE && s->close_at[p] < upto) {
            s->close_at[p] = NONE;
        }
    }
}

/* ── inline ────────────────────────────────────────────────────────────── */

/* A backslash before punctuation: dimmed, and the character after it is only itself. */
static uint32_t escape(struct scan *s, uint32_t at) {
    if (at + 1u < s->n && is_punctuation(s->text[at + 1u])) {
        mark(s, at, at + 1u);
        return at + 2u;
    }
    return at + 1u;
}

/* The next run of exactly `length` backticks from `from` on, or NONE. */
static uint32_t find_ticks(const struct scan *s, uint32_t from, uint32_t length) {
    const char *tick;
    while (from < s->n && (tick = memchr(s->text + from, '`', s->n - from)) != NULL) {
        uint32_t at = (uint32_t)(tick - s->text), found = run(s, at, '`');
        if (found == length) {
            return at;
        }
        from = at + found;
    }
    return NONE;
}

/* A run of backticks: with its like further on, a code span, whose inside is not looked at. */
static uint32_t ticks(struct scan *s, uint32_t at) {
    uint32_t length = run(s, at, '`');
    uint32_t close = length <= TICKS_MAX && !s->no_ticks[length] ? find_ticks(s, at + length, length) : NONE;
    uint8_t style;
    if (close == NONE) {
        s->no_ticks[length <= TICKS_MAX ? length : 0] = true;
        return at + length;
    }
    mark(s, at, at + length);
    style = style_now(s) | MD_CODE_SPAN;
    emit(s, at + length, close, style);
    emit(s, close, close + length, MD_MARK);
    s->piece = close + length;
    close_the_passed(s, close + length);
    return close + length;
}

/* Whether the run of `c`, `length` long at `at`, may close emphasis: text
 * stands right before it, and for '_' no word goes on after it. */
static bool closes_emphasis(const struct scan *s, uint32_t at, char c, uint32_t length) {
    bool word_after = at + length < s->n && is_word(s->text[at + length]);
    return at > 0 && !is_blank(s->text[at - 1u]) && (c == '*' || !word_after);
}

/* The next run of exactly `length` of `c` from `from` on that may close, or NONE. */
static uint32_t find_emphasis_end(const struct scan *s, uint32_t from, char c, uint32_t length) {
    uint32_t at = from;
    while (at < s->n) {
        uint32_t found = s->text[at] == c ? run(s, at, c) : 0;
        if (found == length && closes_emphasis(s, at, c, length)) {
            return at;
        }
        at += found != 0 ? found : s->text[at] == '\\' ? 2u : 1u;
    }
    return NONE;
}

/* Whether the run at `at` may open emphasis: text follows it at once, and for '_' no word runs into it. */
static bool opens_emphasis(const struct scan *s, uint32_t at, char c, uint32_t length) {
    bool word_before = at > 0 && is_word(s->text[at - 1u]);
    return at + length < s->n && !is_blank(s->text[at + length]) && (c == '*' || !word_before);
}

/* A run of '*' or '_': the closing mark of emphasis that is open, or the
 * opening mark of emphasis that closes further on, or only itself. */
static uint32_t stars(struct scan *s, uint32_t at) {
    char c = s->text[at];
    uint32_t length = run(s, at, c), close;
    enum pair p = (enum pair)((c == '*' ? STAR_1 : LINE_1) + (length <= 3u ? length - 1u : 0u));
    if (length > 3u) {
        return at + length;
    }
    if (s->close_at[p] == at) {
        flush(s, at);
        s->close_at[p] = NONE;
        mark(s, at, at + length);
    } else if (s->close_at[p] == NONE && !s->none_after[p] && opens_emphasis(s, at, c, length)) {
        close = find_emphasis_end(s, at + length, c, length);
        s->none_after[p] = close == NONE;
        if (close != NONE) {
            mark(s, at, at + length);
            s->close_at[p] = close;
        }
    }
    return at + length;
}

/* The ']' that ends a link's text begun at `at`, when "(" and later ")"
 * follow it: `*end` gets the ')'. NONE for a '[' that begins no link. */
static uint32_t find_link_text_end(struct scan *s, uint32_t at, uint32_t *end) {
    uint32_t close = at + 1u;
    const char *paren;
    while (close < s->n && s->text[close] != ']' && s->text[close] != '[') {
        close += s->text[close] == '\\' ? 2u : 1u;
    }
    if (close + 1u >= s->n || s->text[close] != ']' || s->text[close + 1u] != '(') {
        return NONE;
    }
    paren = memchr(s->text + close + 2u, ')', s->n - close - 2u);
    s->none_after[LINK] = paren == NULL;
    *end = paren != NULL ? (uint32_t)(paren - s->text) : NONE;
    return paren != NULL ? close : NONE;
}

/* A '[': the start of a link's text when the rest of a link follows. */
static uint32_t bracket(struct scan *s, uint32_t at) {
    uint32_t end = NONE, close;
    if (s->close_at[LINK] != NONE || s->none_after[LINK]) {
        return at + 1u;
    }
    close = find_link_text_end(s, at, &end);
    if (close != NONE) {
        mark(s, at, at + 1u);
        s->close_at[LINK] = close, s->link_end = end;
    }
    return at + 1u;
}

/* A ']': the end of the open link's text, and after it the address between its brackets. */
static uint32_t bracket_end(struct scan *s, uint32_t at) {
    uint32_t end = s->link_end;
    if (s->close_at[LINK] != at) {
        return at + 1u;
    }
    flush(s, at);
    s->close_at[LINK] = NONE;
    emit(s, at, at + 2u, MD_MARK);
    emit(s, at + 2u, end, MD_URL);
    emit(s, end, end + 1u, MD_MARK);
    s->piece = end + 1u;
    close_the_passed(s, end + 1u);
    return end + 1u;
}

/* What the character at `at` is to the line; where the scan goes on. */
static uint32_t inline_step(struct scan *s, uint32_t at) {
    switch (s->text[at]) {
    case '\\': return escape(s, at);
    case '`': return ticks(s, at);
    case '*':
    case '_': return stars(s, at);
    case '[': return bracket(s, at);
    case ']': return bracket_end(s, at);
    default: return at + 1u;
    }
}

/* The line's text from `from` on: emphasis, code spans, links. */
static void scan_inline(struct scan *s, uint32_t from) {
    uint32_t at = from;
    s->piece = from;
    while (at < s->n) {
        at = inline_step(s, at);
    }
    flush(s, s->n);
}

/* ── blocks ────────────────────────────────────────────────────────────── */

/* Whether the line closes the fence `state` says is open: its character, at least as many, nothing after. */
static bool closes_fence(const struct scan *s, uint16_t state) {
    char c = (state & FENCE_TILDE) != 0 ? '~' : '`';
    uint32_t at = skip_blanks(s, 0), length = run(s, at, c);
    return length >= (state & 0xffu) && skip_blanks(s, at + length) == s->n;
}

/* The state a fence opening at `at` leaves, or MD_OUTSIDE when none opens
 * there: three or more '`' or '~'; after backticks no backtick may follow. */
static uint16_t fence_opened(const struct scan *s, uint32_t at) {
    char c = at < s->n ? s->text[at] : '\0';
    uint32_t length = c == '`' || c == '~' ? run(s, at, c) : 0;
    if (length < 3u || (c == '`' && memchr(s->text + at + length, '`', s->n - at - length) != NULL)) {
        return MD_OUTSIDE;
    }
    return (uint16_t)((c == '~' ? FENCE_TILDE : 0u) | (length < 0xffu ? length : 0xffu));
}

/* Whether the line from `at` is a rule: three or more of one of - * _ and only blanks between. */
static bool is_rule(const struct scan *s, uint32_t at) {
    char c = at < s->n ? s->text[at] : '\0';
    uint32_t count = 0;
    if (c != '-' && c != '*' && c != '_') {
        return false;
    }
    for (uint32_t i = at; i < s->n; i++) {
        if (s->text[i] != c && !is_blank(s->text[i])) {
            return false;
        }
        count += s->text[i] == c ? 1u : 0u;
    }
    return count >= 3u;
}

/* The '>' marks at `at`, each dimmed and counted; where the text behind them begins. */
static uint32_t quote_marks(struct scan *s, struct md_line *line, uint32_t at) {
    while (at < s->n && s->text[at] == '>' && line->quote < UINT8_MAX) {
        emit(s, at, at + 1u, MD_MARK);
        line->quote++;
        at = skip_blanks(s, at + 1u);
    }
    return at;
}

/* A heading's marks at `at` (one to six '#', then a blank or the end): where its text begins, or `at` when there are none. */
static uint32_t heading_marks(struct scan *s, struct md_line *line, uint32_t at) {
    uint32_t length = run(s, at, '#'), after = at + length;
    if (length < 1u || length > 6u || (after < s->n && !is_blank(s->text[after]))) {
        return at;
    }
    line->kind = MD_HEADING, line->level = (uint8_t)length;
    emit(s, at, after, MD_MARK);
    return skip_blanks(s, after);
}

/* How long a list item's marker at `at` is: one of - * +, or up to nine digits and '.' or ')'; 0 for none. A blank or the end must follow. */
static uint32_t list_marker(const struct scan *s, uint32_t at) {
    uint32_t end = at;
    if (at < s->n && (s->text[at] == '-' || s->text[at] == '*' || s->text[at] == '+')) {
        end = at + 1u;
    } else {
        while (end < s->n && end - at < 9u && s->text[end] >= '0' && s->text[end] <= '9') {
            end++;
        }
        end = end > at && end < s->n && (s->text[end] == '.' || s->text[end] == ')') ? end + 1u : at;
    }
    return end > at && (end == s->n || is_blank(s->text[end])) ? end - at : 0;
}

/* A list item's marker at `at`: where the item's text begins, or `at` when there is none. */
static uint32_t list_marks(struct scan *s, struct md_line *line, uint32_t at) {
    uint32_t length = list_marker(s, at);
    if (length == 0) {
        return at;
    }
    line->kind = MD_LIST;
    emit(s, at, at + length, MD_BULLET);
    return skip_blanks(s, at + length);
}

/* A line outside any fence: its quote marks, then what kind it is, then its text. */
static void scan_block(struct scan *s, struct md_line *line) {
    uint32_t at = quote_marks(s, line, skip_blanks(s, 0));
    line->text_at = at;
    line->state = line->quote == 0 ? fence_opened(s, at) : MD_OUTSIDE;
    if (line->state != MD_OUTSIDE) {
        line->kind = MD_FENCE;
        return;
    }
    if (is_rule(s, at)) {
        line->kind = MD_RULE;
        emit(s, at, s->n, MD_MARK);
        return;
    }
    at = heading_marks(s, line, at);
    at = line->kind == MD_HEADING ? at : list_marks(s, line, at);
    line->text_at = at;
    scan_inline(s, at);
}

struct md_line md_scan(const char *text, uint32_t n, uint16_t state, struct md_span *span, uint32_t room) {
    struct scan s = {.text = text, .n = n, .span = span, .room = room};
    struct md_line line = {.kind = MD_PARAGRAPH, .state = state};
    for (int p = 0; p < PAIRS; p++) {
        s.close_at[p] = NONE;
    }
    if (state == MD_OUTSIDE) {
        scan_block(&s, &line);
    } else if (closes_fence(&s, state)) {
        line.kind = MD_FENCE, line.state = MD_OUTSIDE;
    } else {
        line.kind = MD_CODE;
    }
    line.spans = s.spans;
    return line;
}
