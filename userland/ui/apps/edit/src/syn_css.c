/* CSS coloured. Where it is in a style sheet decides what a word is: a
 * selector outside a rule's braces, a property before the ':' inside them,
 * a value after it. An at-rule whose block holds rules again (@media) keeps
 * the selectors' place inside its braces.
 *
 * The state is the place (two bits), whether a comment is open, and whether
 * an at-rule's prelude is being read and is such an at-rule's. A string ends with its line.
 * How deep the braces are is not kept: a place is all that colours. */
#include <string.h>

#include "syn_scan.h"

enum { IN_SELECTOR, IN_PROPERTY, IN_VALUE, PLACES };

#define PLACE_MASK 3u
#define IN_COMMENT 4u /* a comment is open */
#define NESTING 8u    /* the prelude is of an at-rule whose block holds rules */
#define PRELUDE 16u   /* an at-rule's prelude is being read: its words are no selectors */
#define CARRIED (IN_COMMENT | NESTING | PRELUDE)

struct css {
    const char *text;
    uint32_t n;
    struct syn_sink *sink;
    uint32_t place, flags;
};

static uint32_t span_to(struct css *c, uint32_t from, uint32_t to, uint8_t class) {
    syn_emit(c->sink, from, to, class);
    return to;
}

static bool is_name_byte(char ch) {
    return syn_is_word(ch) || ch == '-';
}

/* What a selector is written with besides names: .class #id :hover *, [type=text], :not(.x). */
static bool is_selector_byte(char ch) {
    return is_name_byte(ch) || syn_is_in(".#:*[]=()^$|&%", ch);
}

/* A comment begun at `start`, looked through from `from`: to its end, or to the line's and left open. */
static uint32_t comment(struct css *c, uint32_t start, uint32_t from) {
    uint32_t close = syn_find(c->text, c->n, from, "*/", false);
    c->flags = close < c->n ? c->flags & ~IN_COMMENT : c->flags | IN_COMMENT;
    return span_to(c, start, close < c->n ? close + 2u : c->n, SYN_COMMENT);
}

/* A string from its quote at `at` to the same quote, or the line's end. */
static uint32_t string(struct css *c, uint32_t at) {
    uint32_t end = at + 1u;
    while (end < c->n && c->text[end] != c->text[at]) {
        end += c->text[end] == '\\' ? 2u : 1u;
    }
    return span_to(c, at, end < c->n ? end + 1u : c->n, SYN_STRING);
}

/* A '{': a rule's declarations begin, or the rules inside an at-rule that holds rules. */
static uint32_t open_brace(struct css *c, uint32_t at) {
    c->place = (c->flags & NESTING) != 0 ? IN_SELECTOR : IN_PROPERTY;
    c->flags &= ~(NESTING | PRELUDE);
    return at + 1u;
}

static uint32_t close_brace(struct css *c, uint32_t at) {
    c->place = IN_SELECTOR, c->flags &= ~(NESTING | PRELUDE);
    return at + 1u;
}

/* An at-rule's word at the '@' at `at`; one whose block holds rules is remembered until its '{'. */
static uint32_t at_rule(struct css *c, uint32_t at) {
    static const char *const holds_rules[] = {"media", "supports", "layer", "container", "document", "keyframes", "-webkit-keyframes"};
    uint32_t end = syn_run(c->text, c->n, at + 1u, is_name_byte);
    for (uint32_t i = 0; i < sizeof holds_rules / sizeof holds_rules[0]; i++) {
        if (end - at - 1u == strlen(holds_rules[i]) && syn_starts(c->text, c->n, at + 1u, holds_rules[i], true)) {
            c->flags |= NESTING;
        }
    }
    c->flags |= PRELUDE;
    return span_to(c, at, end, SYN_AT_RULE);
}

/* A number with its unit (12px, 1.5em, 50%, -3), from its sign, point or first digit at `at`. */
static uint32_t number(struct css *c, uint32_t at) {
    uint32_t end = at + 1u;
    while (end < c->n && (syn_is_word(c->text[end]) || c->text[end] == '.' || c->text[end] == '%')) {
        end++;
    }
    return span_to(c, at, end, SYN_NUMBER);
}

static bool begins_number(const struct css *c, uint32_t at) {
    char ch = c->text[at], next = at + 1u < c->n ? c->text[at + 1u] : '\0';
    bool signed_one = (ch == '-' || ch == '+' || ch == '.') && (syn_is_digit(next) || next == '.');
    return syn_is_digit(ch) || signed_one;
}

/* In an at-rule's prelude (@media (min-width: 600px), @import ...;): its numbers; a name is only itself. */
static uint32_t prelude_step(struct css *c, uint32_t at) {
    char ch = c->text[at];
    if (ch == ';') {
        c->flags &= ~(NESTING | PRELUDE);
        return at + 1u;
    }
    if (syn_is_digit(ch)) {
        return number(c, at);
    }
    return is_name_byte(ch) ? syn_run(c->text, c->n, at, is_name_byte) : at + 1u;
}

/* Outside a rule's braces: an at-rule's word and prelude, a selector's run, or one character of no note. */
static uint32_t selector_step(struct css *c, uint32_t at) {
    char ch = c->text[at];
    if (ch == '@') {
        return at_rule(c, at);
    }
    if ((c->flags & PRELUDE) != 0) {
        return prelude_step(c, at);
    }
    if (syn_is_digit(ch)) {
        return number(c, at);
    }
    return is_selector_byte(ch) ? span_to(c, at, syn_run(c->text, c->n, at, is_selector_byte), SYN_SELECTOR) : at + 1u;
}

/* Inside the braces, before a ':': a property's name. */
static uint32_t property_step(struct css *c, uint32_t at) {
    char ch = c->text[at];
    if (ch == ':') {
        c->place = IN_VALUE;
        return at + 1u;
    }
    return is_name_byte(ch) ? span_to(c, at, syn_run(c->text, c->n, at, is_name_byte), SYN_PROPERTY) : at + 1u;
}

/* After the ':': numbers with units, #colours, !important; a name is only itself. */
static uint32_t value_step(struct css *c, uint32_t at) {
    char ch = c->text[at];
    bool colour = ch == '#' && at + 1u < c->n && syn_is_hex(c->text[at + 1u]);
    if (ch == ';') {
        c->place = IN_PROPERTY;
        return at + 1u;
    }
    if (colour) {
        return span_to(c, at, syn_run(c->text, c->n, at + 1u, syn_is_hex), SYN_COLOUR);
    }
    if (begins_number(c, at)) {
        return number(c, at);
    }
    if (ch == '!') {
        return span_to(c, at, syn_run(c->text, c->n, at + 1u, is_name_byte), SYN_KEYWORD);
    }
    return is_name_byte(ch) ? syn_run(c->text, c->n, at, is_name_byte) : at + 1u;
}

typedef uint32_t (*place_step)(struct css *c, uint32_t at);

static const place_step step_of_place[PLACES] = {[IN_SELECTOR] = selector_step, [IN_PROPERTY] = property_step, [IN_VALUE] = value_step};

/* What begins at `at`: what is the same in every place first, then the place's own. Always further. */
static uint32_t step(struct css *c, uint32_t at) {
    switch (c->text[at]) {
    case ' ':
    case '\t': return at + 1u;
    case '/': return syn_starts(c->text, c->n, at, "/*", false) ? comment(c, at, at + 2u) : at + 1u;
    case '"':
    case '\'': return string(c, at);
    case '{': return open_brace(c, at);
    case '}': return close_brace(c, at);
    default: return step_of_place[c->place](c, at);
    }
}

uint32_t syn_css_scan(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink) {
    struct css c = {.text = text, .n = n, .sink = sink, .place = state & PLACE_MASK, .flags = state & CARRIED};
    uint32_t at = 0;
    c.place = c.place < PLACES ? c.place : IN_SELECTOR;
    if ((c.flags & IN_COMMENT) != 0) {
        at = comment(&c, 0, 0);
    }
    while (at < n) {
        at = step(&c, at);
    }
    return c.place | c.flags;
}
