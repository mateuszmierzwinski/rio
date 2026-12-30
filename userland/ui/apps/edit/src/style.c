#include "style.h"

#include <stddef.h>

static const float px_of_size[STYLE_SIZES] = {15.0f, 28.0f, 24.0f, 20.0f, 18.0f, 16.0f, 15.0f};
static const int32_t row_of_size[STYLE_SIZES] = {22, 40, 34, 30, 26, 24, 22};
static const int32_t baseline_of_size[STYLE_SIZES] = {16, 29, 25, 22, 19, 17, 16};

/* The size a line's text has: a heading's by its level, else the body's. */
static uint8_t size_of(const struct md_line *line) {
    bool heading = line != NULL && line->kind == MD_HEADING && line->level >= 1 && line->level < STYLE_SIZES;
    return heading ? line->level : 0;
}

struct style style_plain(void) {
    return (struct style){.face = FACE_MONO, .size = 0, .ink = INK_TEXT};
}

struct style style_of_class(uint8_t class) {
    static const uint8_t ink_of_class[SYN_CLASSES] = {
        [SYN_TEXT] = INK_TEXT,       [SYN_COMMENT] = INK_COMMENT, [SYN_STRING] = INK_STRING,     [SYN_NUMBER] = INK_NUMBER,
        [SYN_KEYWORD] = INK_KEYWORD, [SYN_TYPE] = INK_TYPE,       [SYN_PREPROC] = INK_PREPROC,   [SYN_VARIABLE] = INK_NAME,
        [SYN_KEY] = INK_NAME,        [SYN_TAG] = INK_TAG,         [SYN_ATTRIBUTE] = INK_NAME,    [SYN_ENTITY] = INK_NUMBER,
        [SYN_SELECTOR] = INK_TAG,    [SYN_PROPERTY] = INK_NAME,   [SYN_AT_RULE] = INK_PREPROC,   [SYN_COLOUR] = INK_NUMBER,
        [SYN_HEADING] = INK_HEADING, [SYN_EMPHASIS] = INK_EMPH,   [SYN_STRONG] = INK_STRONG,     [SYN_CODE] = INK_CODE,
        [SYN_LINK] = INK_LINK,       [SYN_MARK] = INK_DIM,        [SYN_BULLET] = INK_BULLET,     [SYN_QUOTE] = INK_COMMENT,
    };
    struct style s = style_plain();
    s.ink = ink_of_class[class < SYN_CLASSES ? class : SYN_TEXT];
    return s;
}

/* The style of a line's text where no span says otherwise. */
static struct style style_of_line(const struct md_line *line) {
    struct style s = {.face = FACE_REGULAR, .size = size_of(line), .ink = INK_TEXT};
    if (line->kind == MD_HEADING) {
        s.face = FACE_BOLD;
    } else if (line->kind == MD_CODE || line->kind == MD_FENCE) {
        s.face = FACE_MONO;
        s.ink = line->kind == MD_FENCE ? INK_DIM : INK_CODE;
    }
    return s;
}

/* The ink a span's style asks for, the strongest claim first; `otherwise` when it asks for none. */
static uint8_t ink_of_span(uint8_t span, uint8_t otherwise) {
    if ((span & (MD_MARK | MD_URL)) != 0) {
        return INK_DIM;
    }
    if ((span & MD_BULLET) != 0) {
        return INK_BULLET;
    }
    if ((span & MD_CODE_SPAN) != 0) {
        return INK_CODE;
    }
    if ((span & MD_LINK) != 0) {
        return INK_LINK;
    }
    return (span & MD_EMPH) != 0 ? INK_EMPH : otherwise;
}

struct style style_of(const struct md_line *line, uint8_t span) {
    struct style s = style_of_line(line);
    s.ink = ink_of_span(span, s.ink);
    if ((span & MD_STRONG) != 0 && s.face == FACE_REGULAR) {
        s.face = FACE_BOLD;
    }
    if ((span & MD_CODE_SPAN) != 0) {
        s.face = FACE_MONO, s.tinted = true;
    }
    return s;
}

float style_px(struct style s) {
    float px = px_of_size[s.size < STYLE_SIZES ? s.size : 0];
    return s.face == FACE_MONO ? px - 1.0f : px;
}

int32_t style_row_height(const struct md_line *line) {
    return row_of_size[size_of(line)];
}

int32_t style_baseline(const struct md_line *line) {
    return baseline_of_size[size_of(line)];
}
