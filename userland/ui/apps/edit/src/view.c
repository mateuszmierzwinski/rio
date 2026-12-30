#include "view.h"

#include <stdlib.h>
#include <string.h>

#include "utf8.h"

#define ROWS_AT_FIRST 64u

/* ── one line ──────────────────────────────────────────────────────────── */

/* The span style of the line's byte `at`: 0 outside every span. The spans
 * are in order and asked for mostly in order, so the search goes on from
 * where the last one ended. */
static uint8_t span_style_at(struct view *v, uint32_t at, uint32_t *until) {
    const struct span *span = v->span;
    uint32_t spans = v->now.spans;
    if (v->hint > spans || (v->hint > 0 && at < span[v->hint - 1u].end)) {
        v->hint = 0;
    }
    while (v->hint < spans && span[v->hint].end <= at) {
        v->hint++;
    }
    if (v->hint < spans && span[v->hint].start <= at) {
        *until = span[v->hint].end;
        return span[v->hint].style;
    }
    *until = v->hint < spans ? span[v->hint].start : v->now.n;
    return 0;
}

/* The style of the laid-out line's byte `at`, and in `*until` how far it holds. */
static struct style style_at(struct view *v, uint32_t at, uint32_t *until) {
    uint8_t span;
    if (v->now.spans == 0 && !v->rich) {
        *until = v->now.n;
        return style_of_class(v->now.ground);
    }
    span = span_style_at(v, at, until);
    if (v->rich) {
        return style_of(&v->now.md, span);
    }
    return style_of_class(span != SYN_TEXT ? span : v->now.ground);
}

/* wrap's measure: a character of the laid-out line, in the style it has there. */
static float measure_in_line(void *ctx, const char *text, uint32_t at, uint32_t bytes) {
    struct view *v = ctx;
    uint32_t until, ignored, after = at + bytes;
    uint32_t cp = utf8_decode(text + at, bytes, &ignored);
    uint32_t next = after < v->now.n ? utf8_decode(text + after, v->now.n - after, &ignored) : 0;
    return v->measure(v->ctx, style_at(v, at, &until), cp, next);
}

/* How far in a line's rows after the first begin: under its own text, when
 * it stands behind a list marker or a quote's mark, and never past half the page. */
static float hanging_indent(const struct view *v, const struct view_line *line) {
    struct wrap_row before = {0, line->md.text_at};
    float x;
    if (!v->rich || !v->mode.wrap || line->md.text_at == 0 || (line->md.kind != MD_LIST && line->md.quote == 0)) {
        return 0.0f;
    }
    x = wrap_x(&line->wrap, before, line->md.text_at);
    return x < v->mode.width / 2.0f ? x : v->mode.width / 2.0f;
}

/* Room for `rows` rows; false with no memory (the room stays as it was). */
static bool room_for_rows(struct view *v, uint32_t rows) {
    struct wrap_row *grown;
    if (rows <= v->row_room) {
        return true;
    }
    grown = realloc(v->row, (size_t)rows * sizeof *grown);
    if (grown == NULL) {
        return false;
    }
    v->row = grown, v->row_room = rows;
    return true;
}

/* The laid-out line's rows: wrapped once to count them, and again when there were more than there was room for. */
static void wrap_the_line(struct view *v) {
    struct view_line *line = &v->now;
    line->rows = wrap_rows(&line->wrap, v->row, v->row_room);
    if (line->rows > v->row_room && room_for_rows(v, line->rows)) {
        line->rows = wrap_rows(&line->wrap, v->row, v->row_room);
    }
    line->rows = line->rows < v->row_room ? line->rows : v->row_room;
    line->row = v->row;
}

/* The laid-out line's structure found, after lines that left `state`: its
 * kind and marks for the preview styling, its classes for a language's
 * colours, nothing for plain text. */
static void scan_the_line(struct view *v, uint32_t state) {
    struct view_line *line = &v->now;
    struct syn_line coloured = {.ground = SYN_TEXT};
    line->md = (struct md_line){.kind = MD_PARAGRAPH};
    if (v->rich) {
        line->md = md_scan(line->text, line->n, (uint16_t)state, v->span, VIEW_SPANS);
        coloured.spans = line->md.spans, coloured.state = line->md.state;
    } else {
        coloured = syn_scan((enum syn_language)v->mode.language, line->text, line->n, state, v->span, VIEW_SPANS);
    }
    line->span = v->span, line->spans = coloured.spans;
    line->ground = coloured.ground, line->state_after = coloured.state;
}

/* Line `index` scanned and wrapped into `now`, after lines that left `state`. */
static void lay_out(struct view *v, uint32_t index, uint32_t state) {
    struct view_line *line = &v->now;
    uint32_t start = buffer_line_start(v->text, index), n = buffer_line_end(v->text, index) - start;
    v->now_good = false, v->hint = 0;
    line->index = index;
    line->text = buffer_span(v->text, start, &n);
    line->n = n;
    scan_the_line(v, state);
    line->row_height = style_row_height(v->rich ? &line->md : NULL);
    line->baseline = style_baseline(v->rich ? &line->md : NULL);
    line->wrap = (struct wrap_text){.text = line->text, .n = n, .measure = measure_in_line, .ctx = v};
    line->wrap.width = v->mode.wrap ? v->mode.width : VIEW_UNWRAPPED;
    line->wrap.tab = VIEW_TAB_COLUMNS * v->measure(v->ctx, style_plain(), ' ', 0);
    line->wrap.indent = hanging_indent(v, line);
    wrap_the_line(v);
    v->now_good = true, v->now_revision = v->text->revision;
}

/* ── the page ──────────────────────────────────────────────────────────── */

/* Whether a mode shows Markdown's preview styling: it asks for it, of a Markdown file. */
static bool is_rich(struct view_mode mode) {
    return mode.preview && mode.language == LANG_MARKDOWN;
}

bool view_init(struct view *v, struct buffer *text, view_measure measure, void *ctx, struct view_mode mode) {
    *v = (struct view){.text = text, .measure = measure, .ctx = ctx, .mode = mode, .rich = is_rich(mode)};
    v->span = malloc(VIEW_SPANS * sizeof *v->span);
    if (v->span == NULL || !room_for_rows(v, ROWS_AT_FIRST)) {
        view_free(v);
        return false;
    }
    buffer_dirty_all(text);
    return true;
}

void view_free(struct view *v) {
    free(v->span);
    free(v->row);
    free(v->top);
    *v = (struct view){0};
}

void view_shape(struct view *v, struct view_mode mode) {
    v->mode = mode, v->rich = is_rich(mode);
    v->now_good = false;
    buffer_dirty_all(v->text);
}

/* Room for every line's top and the page's height; false with no memory. */
static bool room_for_tops(struct view *v) {
    uint32_t wanted = v->text->lines + 1u;
    uint32_t *grown;
    if (wanted <= v->top_room) {
        return true;
    }
    wanted += wanted / 4u + 64u;
    grown = realloc(v->top, (size_t)wanted * sizeof *grown);
    if (grown == NULL) {
        return false;
    }
    v->top = grown, v->top_room = wanted;
    return true;
}

/* The lines from the first changed one laid out again, until one that did
 * not change is found with the same state before it as it had: the line
 * after the last one laid out. */
static uint32_t lay_out_the_changed(struct view *v) {
    struct buffer *b = v->text;
    uint32_t i = b->dirty_from;
    uint32_t state = b->line[i].carry;
    for (; i < b->lines; i++) {
        if (i >= b->dirty_to && b->line[i].carry == state && b->line[i].laid != 0) {
            break;
        }
        lay_out(v, i, state);
        b->line[i].carry = state;
        b->line[i].laid = v->now.rows * (uint32_t)v->now.row_height;
        state = v->now.state_after;
    }
    return i;
}

/* Every line's top from line `from` on, and the page's height after the last. */
static void stack_from(struct view *v, uint32_t from) {
    const struct buffer *b = v->text;
    uint32_t top = from != 0 ? v->top[from] : 0;
    for (uint32_t i = from; i < b->lines; i++) {
        v->top[i] = top;
        top += b->line[i].laid;
    }
    v->top[b->lines] = top;
}

bool view_refresh(struct view *v, int32_t *from, int32_t *to) {
    struct buffer *b = v->text;
    uint32_t first = b->dirty_from, last;
    if (!room_for_tops(v)) {
        return false;
    }
    if (b->dirty_from == b->dirty_to) {
        first = b->lines, last = b->lines;
    } else {
        last = lay_out_the_changed(v);
        stack_from(v, first);
        buffer_clean(b);
    }
    if (from != NULL) {
        *from = (int32_t)v->top[first];
    }
    if (to != NULL) {
        *to = (int32_t)v->top[last];
    }
    return true;
}

int32_t view_height(const struct view *v) {
    return (int32_t)v->top[v->text->lines];
}

uint32_t view_line_at(const struct view *v, int32_t y) {
    uint32_t low = 0, high = v->text->lines;
    while (high - low > 1u) {
        uint32_t middle = low + (high - low) / 2u;
        if ((int32_t)v->top[middle] <= y) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

const struct view_line *view_line(struct view *v, uint32_t index) {
    index = index < v->text->lines ? index : v->text->lines - 1u;
    if (!v->now_good || v->now.index != index || v->now_revision != v->text->revision) {
        lay_out(v, index, v->text->line[index].carry);
    }
    v->now.top = (int32_t)v->top[index];
    return &v->now;
}

/* The row of a laid-out line that holds the line's byte `at`: the last one that begins at or before it. */
static uint32_t row_of(const struct view_line *line, uint32_t at) {
    uint32_t low = 0, high = line->rows;
    while (high - low > 1u) {
        uint32_t middle = low + (high - low) / 2u;
        if (line->row[middle].start <= at) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

struct view_place view_place(struct view *v, uint32_t at) {
    uint32_t index = buffer_line_of(v->text, at);
    const struct view_line *line = view_line(v, index);
    uint32_t in_line = at - buffer_line_start(v->text, index);
    uint32_t row = row_of(line, in_line < line->n ? in_line : line->n);
    return (struct view_place){.line = index, .row = row, .x = wrap_x(&line->wrap, line->row[row], in_line),
                               .y = line->top + (int32_t)row * line->row_height, .height = line->row_height};
}

/* The last place in row `row` a caret can stand and still be drawn in it:
 * the row's end in a line's last row, else one character before it. */
static uint32_t last_place_in_row(const struct view_line *line, uint32_t row) {
    uint32_t end = line->row[row].end;
    if (row + 1u >= line->rows || end <= line->row[row].start) {
        return end;
    }
    end--;
    while (end > line->row[row].start && utf8_is_tail(line->text[end])) {
        end--;
    }
    return end;
}

uint32_t view_at(struct view *v, float x, int32_t y) {
    int32_t height = view_height(v);
    const struct view_line *line;
    uint32_t row, in_line, last;
    y = y < 0 ? 0 : y >= height ? height - 1 : y;
    line = view_line(v, view_line_at(v, y));
    row = (uint32_t)((y - line->top) / line->row_height);
    row = row < line->rows ? row : line->rows - 1u;
    in_line = wrap_at(&line->wrap, line->row[row], x);
    last = last_place_in_row(line, row);
    return buffer_line_start(v->text, line->index) + (in_line < last ? in_line : last);
}

uint32_t view_row_start(struct view *v, uint32_t at) {
    struct view_place place = view_place(v, at);
    return buffer_line_start(v->text, place.line) + v->now.row[place.row].start;
}

uint32_t view_row_end(struct view *v, uint32_t at) {
    struct view_place place = view_place(v, at);
    return buffer_line_start(v->text, place.line) + last_place_in_row(&v->now, place.row);
}

/* ── pieces ────────────────────────────────────────────────────────────── */

/* Where the piece that begins at the line's byte `at` ends: at the row's
 * end, where the style changes, before a tab, or at its longest. A tab is
 * a piece of its own. */
static uint32_t piece_end(const struct view_line *line, uint32_t at, uint32_t limit) {
    uint32_t end = at, bytes = 1;
    if (line->text[at] == '\t') {
        return at + 1u;
    }
    limit = limit - at > VIEW_PIECE_BYTES ? at + VIEW_PIECE_BYTES : limit;
    while (end < limit && line->text[end] != '\t') {
        (void)utf8_decode(line->text + end, line->n - end, &bytes);
        if (end + bytes > limit) {
            break;
        }
        end += bytes;
    }
    return end > at ? end : at + bytes;
}

uint32_t view_pieces_within(struct view *v, const struct view_line *line, uint32_t row, float from, float to, struct view_piece *piece,
                            uint32_t room) {
    struct wrap_row r = line->row[row];
    float x = wrap_row_x(&line->wrap, r);
    uint32_t count = 0, at = r.start, bytes = 1;
    while (at < r.end && count < room && x < to) {
        uint32_t until = r.end;
        struct view_piece p = {.start = at, .x = x, .style = style_at(v, at, &until), .tab = line->text[at] == '\t'};
        p.end = piece_end(line, at, until < r.end ? until : r.end);
        for (; at < p.end; at += bytes) {
            x = wrap_advance(&line->wrap, at, x, &bytes);
        }
        p.width = x - p.x;
        if (x > from) {
            piece[count++] = p;
        }
    }
    return count;
}

uint32_t view_pieces(struct view *v, const struct view_line *line, uint32_t row, struct view_piece *piece, uint32_t room) {
    return view_pieces_within(v, line, row, -VIEW_UNWRAPPED, VIEW_UNWRAPPED, piece, room);
}

float view_widest(struct view *v, int32_t from, int32_t to) {
    float widest = 0.0f;
    for (uint32_t index = view_line_at(v, from); index < v->text->lines && (int32_t)v->top[index] < to; index++) {
        const struct view_line *line = view_line(v, index);
        float width = wrap_x(&line->wrap, line->row[0], line->row[0].end);
        widest = width > widest ? width : widest;
    }
    return widest;
}
