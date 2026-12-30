/* HTML coloured: tags, attribute names and values, comments, entities, the
 * doctype. Between <style> and </style> the text is CSS's (syn_css_scan),
 * between <script> and </script> JavaScript's (the engine with its table):
 * each reads its part of a line as text of its own, and its state rides in
 * this one's upper bits.
 *
 * The state: where the line ends (in text, a comment, a tag, a quoted
 * value, the doctype, a style sheet, a script), which element the open tag
 * is (it decides what follows its '>'), which quote the value is in, and
 * the embedded language's own state. */
#include <string.h>

#include "syn_code.h"
#include "syn_scan.h"

enum { IN_TEXT, IN_COMMENT, IN_TAG, IN_VALUE, IN_DOCTYPE, IN_STYLE, IN_SCRIPT, MODES };
enum { ELEMENT_OTHER, ELEMENT_STYLE, ELEMENT_SCRIPT };

#define MODE_MASK 0xfu
#define ELEMENT_SHIFT 4u
#define ELEMENT_MASK 3u
#define SINGLE_QUOTED 0x40u
#define INNER_SHIFT 8u
#define ENTITY_MOST 32u /* a longer run after '&' is no entity */

struct html {
    const char *text;
    uint32_t n;
    struct syn_sink *sink;
    uint32_t mode, element, inner; /* inner: the embedded language's state */
    char quote;                    /* of the value that is open */
    bool after_equals;             /* in a tag: what comes next is a value */
};

static uint32_t span_to(struct html *h, uint32_t from, uint32_t to, uint8_t class) {
    syn_emit(h->sink, from, to, class);
    return to;
}

/* What a tag's or an attribute's name is written with. */
static bool is_name_byte(char ch) {
    return syn_is_word(ch) || ch == '-' || ch == ':' || ch == '.';
}

static bool is_entity_byte(char ch) {
    return syn_is_word(ch) || ch == '#';
}

/* What runs from `start` to `close` (looked for from `from`), in `class`:
 * to its end, where the text goes on, or to the line's, the mode kept. */
static uint32_t until(struct html *h, uint32_t start, uint32_t from, const char *close, uint8_t class) {
    uint32_t found = syn_find(h->text, h->n, from, close, false), length = (uint32_t)strlen(close);
    if (found >= h->n) {
        return span_to(h, start, h->n, class);
    }
    h->mode = h->mode == IN_VALUE ? IN_TAG : IN_TEXT;
    return span_to(h, start, found + length, class);
}

/* A quoted value begun at `start`, read from `from` to its quote. */
static uint32_t value(struct html *h, uint32_t start, uint32_t from) {
    const char close[2] = {h->quote, '\0'};
    h->mode = IN_VALUE;
    return until(h, start, from, close, SYN_STRING);
}

/* An entity at the '&' at `at`: a short name or number and its ';'. */
static uint32_t entity(struct html *h, uint32_t at) {
    uint32_t end = at + 1u;
    while (end < h->n && end - at < ENTITY_MOST && is_entity_byte(h->text[end])) {
        end++;
    }
    return end > at + 1u && end < h->n && h->text[end] == ';' ? span_to(h, at, end + 1u, SYN_ENTITY) : at + 1u;
}

/* Which element a tag's name (bytes `from` up to `to`) opens, of those whose inside is another language. */
static uint32_t element_of(const struct html *h, uint32_t from, uint32_t to) {
    if (to - from == 5u && syn_starts(h->text, h->n, from, "style", true)) {
        return ELEMENT_STYLE;
    }
    return to - from == 6u && syn_starts(h->text, h->n, from, "script", true) ? ELEMENT_SCRIPT : ELEMENT_OTHER;
}

/* A '<' at `at`: a comment, the doctype, a tag's start, or only a character. */
static uint32_t open_angle(struct html *h, uint32_t at) {
    bool closing = at + 1u < h->n && h->text[at + 1u] == '/';
    uint32_t name = at + (closing ? 2u : 1u), end = syn_run(h->text, h->n, name, is_name_byte);
    if (syn_starts(h->text, h->n, at, "<!--", false)) {
        h->mode = IN_COMMENT;
        return until(h, at, at + 4u, "-->", SYN_COMMENT);
    }
    if (syn_starts(h->text, h->n, at, "<!", false) || syn_starts(h->text, h->n, at, "<?", false)) {
        h->mode = IN_DOCTYPE;
        return until(h, at, at + 2u, ">", SYN_PREPROC);
    }
    if (end == name || !syn_is_letter(h->text[name])) {
        return at + 1u;
    }
    h->mode = IN_TAG, h->after_equals = false;
    h->element = closing ? ELEMENT_OTHER : element_of(h, name, end);
    return span_to(h, at, end, SYN_TAG);
}

/* In text: a tag, an entity, or on to the next of either. */
static uint32_t text_step(struct html *h, uint32_t at) {
    uint32_t end = at;
    if (h->text[at] == '<') {
        return open_angle(h, at);
    }
    if (h->text[at] == '&') {
        return entity(h, at);
    }
    while (end < h->n && h->text[end] != '<' && h->text[end] != '&') {
        end++;
    }
    return end;
}

/* The tag's '>' at `at`: what follows is text, or the inside of a style sheet or a script. */
static uint32_t close_angle(struct html *h, uint32_t at) {
    static const uint32_t mode_after[] = {[ELEMENT_OTHER] = IN_TEXT, [ELEMENT_STYLE] = IN_STYLE, [ELEMENT_SCRIPT] = IN_SCRIPT};
    h->mode = mode_after[h->element <= ELEMENT_SCRIPT ? h->element : ELEMENT_OTHER];
    h->element = ELEMENT_OTHER, h->inner = SYN_START;
    return span_to(h, at, at + 1u, SYN_TAG);
}

static bool is_bare_value_byte(char ch) {
    return !syn_is_blank(ch) && ch != '>';
}

/* Whether a value without quotes begins with `ch`: after '=', anything but a blank, a quote or the tag's end. */
static bool begins_bare_value(const struct html *h, char ch) {
    return h->after_equals && is_bare_value_byte(ch) && ch != '"' && ch != '\'';
}

/* A value without quotes: up to the next blank or the tag's end. */
static uint32_t bare_value(struct html *h, uint32_t at) {
    h->after_equals = false;
    return span_to(h, at, syn_run(h->text, h->n, at, is_bare_value_byte), SYN_STRING);
}

/* Inside a tag: its attributes, their values, and its end. */
static uint32_t tag_step(struct html *h, uint32_t at) {
    char ch = h->text[at];
    if (begins_bare_value(h, ch)) {
        return bare_value(h, at);
    }
    switch (ch) {
    case '>': return close_angle(h, at);
    case '/': return span_to(h, at, at + 1u, SYN_TAG);
    case '=':
        h->after_equals = true;
        return at + 1u;
    case '"':
    case '\'':
        h->quote = ch, h->after_equals = false;
        return value(h, at, at + 1u);
    default: return is_name_byte(ch) ? span_to(h, at, syn_run(h->text, h->n, at, is_name_byte), SYN_ATTRIBUTE) : at + 1u;
    }
}

/* Inside <style> or <script>: up to the tag that ends it (as a browser
 * finds it: the first one, wherever it stands) the bytes are the other
 * language's, read with its state. */
static uint32_t embedded(struct html *h, uint32_t at) {
    bool style = h->mode == IN_STYLE;
    uint32_t end = syn_find(h->text, h->n, at, style ? "</style" : "</script", true);
    struct syn_sink inner = {.span = h->sink->span, .room = h->sink->room, .count = h->sink->count, .base = h->sink->base + at};
    h->inner = style ? syn_css_scan(h->text + at, end - at, h->inner, &inner)
                     : syn_code_scan(&syn_table_javascript, h->text + at, end - at, h->inner, &inner);
    h->sink->count = inner.count;
    if (end < h->n) {
        h->mode = IN_TEXT, h->inner = SYN_START;
    }
    return end;
}

/* What begins at `at`, by where the scan is; always further, but out of an embedded part that is empty. */
static uint32_t step(struct html *h, uint32_t at) {
    switch (h->mode) {
    case IN_COMMENT: return until(h, at, at, "-->", SYN_COMMENT);
    case IN_DOCTYPE: return until(h, at, at, ">", SYN_PREPROC);
    case IN_TAG: return tag_step(h, at);
    case IN_VALUE: return value(h, at, at);
    case IN_STYLE:
    case IN_SCRIPT: return embedded(h, at);
    default: return text_step(h, at);
    }
}

/* The state a line leaves: where it ends, and of the rest only what that place needs, so that equal places are equal states. */
static uint32_t state_of(const struct html *h) {
    bool in_tag = h->mode == IN_TAG || h->mode == IN_VALUE, embedded_now = h->mode == IN_STYLE || h->mode == IN_SCRIPT;
    uint32_t state = h->mode;
    state |= in_tag ? h->element << ELEMENT_SHIFT : 0u;
    state |= h->mode == IN_VALUE && h->quote == '\'' ? SINGLE_QUOTED : 0u;
    return state | (embedded_now ? h->inner << INNER_SHIFT : 0u);
}

uint32_t syn_html_scan(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink) {
    struct html h = {.text = text, .n = n, .sink = sink, .mode = state & MODE_MASK, .element = (state >> ELEMENT_SHIFT) & ELEMENT_MASK,
                     .inner = state >> INNER_SHIFT, .quote = (state & SINGLE_QUOTED) != 0 ? '\'' : '"'};
    uint32_t at = 0;
    h.mode = h.mode < MODES ? h.mode : IN_TEXT;
    while (at < n) {
        at = step(&h, at);
    }
    return state_of(&h);
}
