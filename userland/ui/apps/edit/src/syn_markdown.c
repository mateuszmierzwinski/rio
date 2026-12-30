/* Markdown coloured: markdown.h's scan of the line, its kinds and marks
 * turned into classes. Nothing is larger or bolder here: a heading is a
 * colour. */
#include "markdown.h"
#include "syn_scan.h"

/* The class of a span's marks, the strongest claim first. */
static const struct {
    uint8_t mark, class;
} class_of_mark[] = {
    {MD_MARK, SYN_MARK},        {MD_URL, SYN_MARK},   {MD_BULLET, SYN_BULLET},  {MD_CODE_SPAN, SYN_CODE},
    {MD_LINK, SYN_LINK},        {MD_STRONG, SYN_STRONG}, {MD_EMPH, SYN_EMPHASIS},
};

static uint8_t class_of_span(uint8_t marks) {
    for (uint32_t i = 0; i < sizeof class_of_mark / sizeof class_of_mark[0]; i++) {
        if ((marks & class_of_mark[i].mark) != 0) {
            return class_of_mark[i].class;
        }
    }
    return SYN_TEXT;
}

/* The class of a line's bytes that no span holds. */
static uint8_t ground_of(const struct md_line *line) {
    static const uint8_t of_kind[] = {[MD_HEADING] = SYN_HEADING, [MD_FENCE] = SYN_MARK, [MD_CODE] = SYN_CODE};
    uint8_t by_kind = (uint32_t)line->kind < sizeof of_kind ? of_kind[line->kind] : SYN_TEXT;
    return by_kind == SYN_TEXT && line->quote != 0 ? SYN_QUOTE : by_kind;
}

uint32_t syn_markdown_scan(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink) {
    struct md_line line = md_scan(text, n, (uint16_t)state, sink->span, sink->room);
    uint32_t kept = 0;
    for (uint32_t i = 0; i < line.spans; i++) {
        uint8_t class = class_of_span(sink->span[i].style);
        if (class != SYN_TEXT) {
            sink->span[kept] = sink->span[i];
            sink->span[kept++].style = class;
        }
    }
    sink->count = kept, sink->ground = ground_of(&line);
    return line.state;
}
