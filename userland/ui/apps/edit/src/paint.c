#include "paint.h"

#include <math.h>
#include <string.h>

#include "effects.h"
#include "gutter.h"
#include "look.h"
#include "sheet.h"
#include "ui.h"
#include "ui_menu.h"

#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define TEXT_TOP (TOP + 4) /* a little air under the menu bar */
#define MARGIN 8      /* right of the page, before the scroll bar */
#define PIECES 96u    /* a row's pieces at most: what is past them is not drawn */
#define NEWLINE_W 6   /* how far the selection reaches past a row it goes on from */
#define UI_PX 13.0f
#define FIELD_PAD 7   /* left and right of a box's words */

/* What the text is drawn with: the canvas over its rectangle, the one over
 * the page's part of it (right of the line numbers), and the rows, the
 * selection and the caret's line to draw. */
struct pen {
    const struct paint_scene *scene;
    struct canvas area, page;
    int32_t from, to; /* page rows */
    uint32_t selected_from, selected_to;
    uint32_t caret_line;
};

struct paint_layout paint_layout(int32_t width, int32_t height, int32_t numbers, int32_t panel) {
    int32_t text_h = height - TEXT_TOP - PAINT_STATUS_H - panel;
    return (struct paint_layout){
        .text = {0, TEXT_TOP, width - PAINT_SCROLL_W, text_h},
        .bar = {width - PAINT_SCROLL_W, TEXT_TOP + 2, PAINT_SCROLL_W - 3, text_h - 4},
        .panel = {0, TEXT_TOP + text_h, width, panel},
        .status = {0, height - PAINT_STATUS_H, width, PAINT_STATUS_H},
        .numbers = numbers,
    };
}

float paint_page_width(const struct paint_layout *l) {
    int32_t width = l->text.w - l->numbers - PAINT_GUTTER - MARGIN;
    return (float)(width > 40 ? width : 40);
}

int32_t paint_page_x(const struct paint_layout *l) {
    return l->text.x + l->numbers + PAINT_GUTTER;
}

static struct paint_layout layout_of(const struct paint_scene *s) {
    return paint_layout(s->window->width, s->window->height, s->numbers, s->panel);
}

struct scrollbar paint_scrollbar_of(const struct paint_scene *s) {
    struct paint_layout l = layout_of(s);
    return (struct scrollbar){.track = l.bar.h, .total = view_height(s->view), .shown = l.text.h, .at = s->scroll};
}

/* The canvas over the part of `c` that `r` names, cut to what of it lies in `c`. */
static struct canvas part_of(const struct canvas *c, struct canvas_rect r) {
    struct canvas_rect in = canvas_clip(c, r);
    return (struct canvas){.px = c->px + (size_t)in.y * (size_t)c->stride + (size_t)in.x, .width = in.w, .height = in.h, .stride = c->stride};
}

/* ── inks ──────────────────────────────────────────────────────────────── */

/* An ink's colour, by day and on dark glass. */
static canvas_color ink_colour(uint8_t ink) {
    static const uint8_t rgb[INKS][2][3] = {
        [INK_EMPH] = {{150, 70, 10}, {245, 180, 110}},    [INK_LINK] = {{25, 95, 200}, {125, 175, 255}},
        [INK_BULLET] = {{195, 45, 90}, {255, 135, 160}},  [INK_CODE] = {{15, 105, 85}, {125, 225, 190}},
        [INK_COMMENT] = {{110, 120, 130}, {140, 152, 165}}, [INK_STRING] = {{170, 50, 40}, {245, 150, 130}},
        [INK_NUMBER] = {{155, 85, 0}, {240, 190, 110}},   [INK_KEYWORD] = {{25, 80, 190}, {120, 170, 255}},
        [INK_TYPE] = {{0, 115, 130}, {110, 215, 225}},    [INK_PREPROC] = {{125, 55, 160}, {210, 155, 245}},
        [INK_NAME] = {{15, 110, 70}, {130, 225, 170}},    [INK_TAG] = {{150, 40, 110}, {250, 145, 205}},
        [INK_HEADING] = {{20, 70, 170}, {130, 180, 255}}, [INK_STRONG] = {{180, 40, 60}, {255, 140, 150}},
    };
    const uint8_t *c = rgb[ink < INKS ? ink : INK_TEXT][look_dark() ? 1 : 0];
    if (ink == INK_DIM) {
        return look_grey();
    }
    return ink == INK_TEXT || ink >= INKS ? look_ink() : canvas_rgba(c[0], c[1], c[2], 255);
}

/* The faint ground under code, a quote and the scroll bar's track: darker by day, lighter on dark glass. */
static canvas_color tint(uint8_t alpha) {
    return look_dark() ? canvas_rgba(255, 255, 255, alpha) : canvas_rgba(0, 20, 40, alpha);
}

static canvas_color accent(uint8_t alpha) {
    return canvas_rgba(46, 140, 220, alpha);
}

/* ── the text ──────────────────────────────────────────────────────────── */

/* Where the page's x stands on the page's canvas, scrolled sideways as it is. */
static int32_t on_page(const struct pen *p, float x) {
    return PAINT_GUTTER + (int32_t)lroundf(x) - p->scene->sideways;
}

/* A row's ground: the caret's line faintly marked; with the preview styling a
 * code block's tint from edge to edge, a quote's fainter one with its bar. */
static void paint_ground(struct pen *p, const struct view_line *line, int32_t y) {
    struct canvas_rect row = {0, y, p->page.width, line->row_height};
    if (line->md.kind == MD_CODE || line->md.kind == MD_FENCE) {
        canvas_fill_over(&p->page, row, tint(22));
    } else if (line->md.quote != 0) {
        canvas_fill_over(&p->page, row, tint(10));
        canvas_fill_over(&p->page, (struct canvas_rect){3, y, 3, line->row_height}, accent(150));
    }
    if (line->index == p->caret_line) {
        canvas_fill_over(&p->page, row, tint(11));
    }
}

/* A line's number at its first row, right against the gutter's line: the caret's line in full ink, the others dimmed. */
static void paint_number(struct pen *p, const struct view_line *line, int32_t y) {
    const struct canvas_font *font = faces_font(p->scene->faces, style_plain());
    float px = style_px(style_plain());
    char number[GUTTER_NUMBER];
    if (p->scene->numbers <= 0) {
        return;
    }
    (void)gutter_number(line->index, number);
    (void)canvas_text(&p->area, font, p->scene->numbers - GUTTER_PAD - canvas_text_width(font, px, number), y + line->baseline, px,
                      number, line->index == p->caret_line ? look_ink() : look_grey());
}

/* The part of the selection that lies in a row, and a little past its end when the selection goes on to the next. */
static void paint_selection(struct pen *p, const struct view_line *line, uint32_t row, int32_t y) {
    uint32_t start = buffer_line_start(p->scene->view->text, line->index);
    uint32_t row_from = start + line->row[row].start, row_to = start + line->row[row].end;
    uint32_t from = p->selected_from > row_from ? p->selected_from : row_from;
    uint32_t to = p->selected_to < row_to ? p->selected_to : row_to;
    bool begins_after = row + 1u == line->rows ? p->selected_from > row_to : p->selected_from >= row_to;
    int32_t x0, x1;
    if (p->selected_from == p->selected_to || p->selected_to <= row_from || begins_after) {
        return;
    }
    x0 = on_page(p, wrap_x(&line->wrap, line->row[row], from - start));
    x1 = on_page(p, wrap_x(&line->wrap, line->row[row], to - start)) + (p->selected_to > row_to ? NEWLINE_W : 0);
    canvas_fill_over(&p->page, (struct canvas_rect){x0, y, x1 - x0, line->row_height}, accent(90));
}

/* One piece: its own ground when it is a code span, then its words in its style's font and ink. */
static void paint_piece(struct pen *p, const struct view_line *line, const struct view_piece *piece, int32_t y) {
    char words[VIEW_PIECE_BYTES + 1u];
    uint32_t n = piece->end - piece->start;
    int32_t x = on_page(p, piece->x);
    if (piece->style.tinted) {
        canvas_round_rect(&p->page, (struct canvas_rect){x - 1, y + 3, (int32_t)ceilf(piece->width) + 2, line->row_height - 6}, 3, tint(26));
    }
    if (piece->tab || n > VIEW_PIECE_BYTES) {
        return;
    }
    memcpy(words, line->text + piece->start, n);
    words[n] = '\0';
    (void)canvas_text(&p->page, faces_font(p->scene->faces, piece->style), x, y + line->baseline, style_px(piece->style), words,
                      ink_colour(piece->style.ink));
}

/* A rule's line, from after its characters to the page's edge, at the row's middle. */
static void paint_rule(struct pen *p, const struct view_line *line, int32_t y) {
    int32_t x = on_page(p, wrap_x(&line->wrap, line->row[0], line->n)) + 8;
    canvas_fill_over(&p->page, (struct canvas_rect){x, y + line->row_height / 2, p->page.width - MARGIN - x, 1}, look_grey());
}

/* Row `row` of a laid-out line, its top at `y` of the text's rectangle. */
static void paint_row(struct pen *p, const struct view_line *line, uint32_t row, int32_t y) {
    struct view_piece piece[PIECES];
    float left = (float)(p->scene->sideways - PAINT_GUTTER);
    uint32_t count;
    paint_ground(p, line, y);
    paint_selection(p, line, row, y);
    count = view_pieces_within(p->scene->view, line, row, left, left + (float)p->page.width, piece, PIECES);
    for (uint32_t i = 0; i < count; i++) {
        paint_piece(p, line, &piece[i], y);
    }
    if (line->md.kind == MD_RULE && row == 0) {
        paint_rule(p, line, y);
    }
    if (row == 0) {
        paint_number(p, line, y);
    }
}

/* The rows of a laid-out line that lie in what is being drawn. */
static void paint_line(struct pen *p, const struct view_line *line) {
    int32_t above = p->from - line->top;
    uint32_t row = above > 0 ? (uint32_t)(above / line->row_height) : 0;
    for (; row < line->rows; row++) {
        int32_t top = line->top + (int32_t)row * line->row_height;
        if (top >= p->to) {
            break;
        }
        paint_row(p, line, row, top - p->scene->scroll);
    }
}

/* The caret, when its row is among those drawn: a thin bar the height of its row. */
static void paint_caret(struct pen *p) {
    struct view_place place = view_place(p->scene->view, p->scene->editor->caret);
    struct canvas_rect bar = {on_page(p, place.x) - 1, place.y - p->scene->scroll + 2, 2, place.height - 4};
    if (place.y < p->to && place.y + place.height > p->from) {
        canvas_fill_over(&p->page, bar, look_ink());
    }
}

/* A bracket of a matched pair marked, when its row is among those drawn. */
static void paint_bracket(struct pen *p, uint32_t at) {
    struct view_place place;
    int32_t width = (int32_t)ceilf(faces_measure(p->scene->faces, style_plain(), '(', 0));
    if (at == PAINT_NO_BRACKET || at >= p->scene->view->text->length) {
        return;
    }
    place = view_place(p->scene->view, at);
    if (place.y < p->to && place.y + place.height > p->from) {
        canvas_round_rect(&p->page, (struct canvas_rect){on_page(p, place.x), place.y - p->scene->scroll + 2, width, place.height - 4}, 3,
                          accent(75));
    }
}

/* The line that ends the line numbers' column, down the rows being drawn. */
static void paint_gutter_line(struct pen *p) {
    if (p->scene->numbers > 0) {
        canvas_fill_over(&p->area, (struct canvas_rect){p->scene->numbers - 1, p->from - p->scene->scroll, 1, p->to - p->from}, tint(60));
    }
}

/* The pen for a scene: the canvases over the text's rectangle and its page, and the rows asked for cut to those that show. */
static struct pen pen_for(const struct paint_scene *s, int32_t from, int32_t to) {
    struct paint_layout l = layout_of(s);
    struct canvas_rect r = canvas_clip(s->window, l.text);
    struct pen p = {.scene = s, .from = from > s->scroll ? from : s->scroll, .to = to < s->scroll + r.h ? to : s->scroll + r.h};
    p.area = part_of(s->window, l.text);
    p.page = part_of(&p.area, (struct canvas_rect){s->numbers, 0, p.area.width - s->numbers, p.area.height});
    p.caret_line = buffer_line_of(s->view->text, s->editor->caret);
    (void)editor_selection(s->editor, &p.selected_from, &p.selected_to);
    return p;
}

void paint_text(const struct paint_scene *s, int32_t from, int32_t to) {
    struct pen p = pen_for(s, from, to);
    uint32_t lines = s->view->text->lines;
    if (p.from >= p.to || p.area.width <= 0 || p.area.height <= 0) {
        return;
    }
    canvas_fill(&p.area, (struct canvas_rect){0, p.from - s->scroll, p.area.width, p.to - p.from}, UI_PAPER);
    paint_gutter_line(&p);
    for (uint32_t index = view_line_at(s->view, p.from); index < lines; index++) {
        const struct view_line *line = view_line(s->view, index);
        if (line->top >= p.to) {
            break;
        }
        paint_line(&p, line);
    }
    paint_bracket(&p, s->bracket[0]);
    paint_bracket(&p, s->bracket[1]);
    paint_caret(&p);
}

/* ── around the text ───────────────────────────────────────────────────── */

void paint_scrollbar(const struct paint_scene *s) {
    struct paint_layout l = layout_of(s);
    struct scrollbar bar = paint_scrollbar_of(s);
    struct canvas_rect thumb = {l.bar.x, l.bar.y + scrollbar_thumb_at(&bar), l.bar.w, scrollbar_thumb_length(&bar)};
    canvas_fill(s->window, (struct canvas_rect){l.bar.x, l.text.y, PAINT_SCROLL_W, l.text.h}, UI_PAPER);
    canvas_round_rect(s->window, l.bar, 4, tint(14));
    if (scrollbar_furthest(&bar) > 0) {
        canvas_round_rect(s->window, thumb, 4, tint(90));
    }
}

void paint_status(const struct paint_scene *s, const char *facts, const char *note) {
    struct paint_layout l = layout_of(s);
    const struct canvas_font *font = &s->faces->ui;
    int32_t baseline = l.status.y + 17, after_facts, note_x;
    canvas_fill(s->window, l.status, UI_PAPER);
    canvas_fill_over(s->window, (struct canvas_rect){0, l.status.y, l.status.w, 1}, tint(30));
    after_facts = canvas_text(s->window, font, PAINT_GUTTER, baseline, UI_PX, facts, look_grey()) + 16;
    note_x = l.status.w - PAINT_GUTTER - canvas_text_width(font, UI_PX, note);
    (void)canvas_text(s->window, font, note_x > after_facts ? note_x : after_facts, baseline, UI_PX, note, look_ink());
}

/* ── boxes and buttons ─────────────────────────────────────────────────── */

/* How wide the box's words before its caret are. */
static int32_t width_before_caret(const struct paint_scene *s, const struct field *f) {
    char before[FIELD_BYTES];
    uint32_t n = f->caret < FIELD_BYTES - 1u ? f->caret : FIELD_BYTES - 1u;
    memcpy(before, f->text, n);
    before[n] = '\0';
    return canvas_text_width(&s->faces->ui, UI_PX, before);
}

/* A box being typed in: its words, moved left when the caret would stand past its end, and the caret when it is in it. */
static void paint_field(const struct paint_scene *s, struct canvas_rect box, const struct field *f, bool focused) {
    struct canvas inside = part_of(s->window, (struct canvas_rect){box.x + FIELD_PAD, box.y, box.w - 2 * FIELD_PAD, box.h});
    int32_t caret = width_before_caret(s, f), shift = caret > inside.width - 2 ? caret - (inside.width - 2) : 0;
    canvas_round_rect(s->window, box, 6, look_field(210));
    canvas_round_rect(s->window, (struct canvas_rect){box.x, box.y + box.h - 2, box.w, 2}, 1, focused ? accent(255) : tint(40));
    (void)canvas_text(&inside, &s->faces->ui, -shift, box.h / 2 + 5, UI_PX, f->text, look_ink());
    if (focused) {
        canvas_fill_over(&inside, (struct canvas_rect){caret - shift, 4, 1, box.h - 8}, look_ink());
    }
}

/* A button with its words in its middle: in the accent when it is the chief one or switched on. */
static void paint_button(const struct paint_scene *s, struct canvas_rect b, int32_t radius, const char *label, bool chief) {
    const struct canvas_font *font = &s->faces->ui;
    canvas_round_rect(s->window, b, radius, chief ? accent(255) : tint(30));
    (void)canvas_text(s->window, font, b.x + (b.w - canvas_text_width(font, UI_PX, label)) / 2, b.y + b.h / 2 + 5, UI_PX, label,
                      chief ? canvas_rgba(255, 255, 255, 255) : look_ink());
}

/* ── the find bar ──────────────────────────────────────────────────────── */

/* One of the bar's two boxes with its name before it. */
static void paint_find_box(const struct paint_scene *s, struct canvas_rect bar, enum findbar_part part, const struct paint_find *find) {
    struct canvas_rect box = findbar_rect(bar, part);
    const struct field *f = part == FINDBAR_FIND ? find->find : find->replacement;
    (void)canvas_text(s->window, &s->faces->ui, bar.x + PAINT_GUTTER, box.y + box.h / 2 + 5, UI_PX, findbar_label(part), look_grey());
    paint_field(s, box, f, find->focus == part);
}

void paint_findbar(const struct paint_scene *s, const struct paint_find *find) {
    struct canvas_rect bar = layout_of(s).panel, count = findbar_rect(bar, FINDBAR_COUNT);
    if (bar.h <= 0) {
        return;
    }
    canvas_fill(s->window, bar, UI_PAPER);
    canvas_fill_over(s->window, bar, tint(10));
    canvas_fill_over(s->window, (struct canvas_rect){bar.x, bar.y, bar.w, 1}, tint(30));
    paint_find_box(s, bar, FINDBAR_FIND, find);
    (void)canvas_text(s->window, &s->faces->ui, count.x, count.y + count.h / 2 + 5, UI_PX, find->count, look_grey());
    for (int part = FINDBAR_PREVIOUS; part <= FINDBAR_CLOSE; part++) {
        paint_button(s, findbar_rect(bar, (enum findbar_part)part), 6, findbar_label((enum findbar_part)part),
                     part == FINDBAR_CASE && find->match_case);
    }
    if (find->replacing) {
        paint_find_box(s, bar, FINDBAR_REPLACEMENT, find);
        paint_button(s, findbar_rect(bar, FINDBAR_REPLACE), 6, findbar_label(FINDBAR_REPLACE), false);
        paint_button(s, findbar_rect(bar, FINDBAR_REPLACE_ALL), 6, findbar_label(FINDBAR_REPLACE_ALL), false);
    }
}

/* ── the sheets ────────────────────────────────────────────────────────── */

/* The window's content dimmed and a card over it with its title and the line under it; where the card stands. */
static struct canvas_rect paint_card(const struct paint_scene *s, const char *title, const char *detail) {
    struct canvas_rect card = sheet_card(s->window->width, s->window->height, UI_CONTENT_TOP);
    struct canvas_rect content = {0, UI_CONTENT_TOP, s->window->width, s->window->height - UI_CONTENT_TOP};
    canvas_fill_over(s->window, content, canvas_rgba(0, 0, 0, 70));
    canvas_round_rect(s->window, card, 12, look_glass(245));
    (void)canvas_text(s->window, &s->faces->ui, card.x + 20, card.y + 36, 15.0f, title, look_ink());
    (void)canvas_text(s->window, &s->faces->ui, card.x + 20, card.y + 62, UI_PX, detail, look_grey());
    return card;
}

void paint_sheet(const struct paint_scene *s, const char *question, const char *detail) {
    struct canvas_rect card = paint_card(s, question, detail);
    for (int answer = SHEET_SAVE; answer < SHEET_ANSWERS; answer++) {
        paint_button(s, sheet_button(card, (enum sheet_answer)answer), 8, sheet_label((enum sheet_answer)answer), answer == SHEET_SAVE);
    }
}

void paint_goto(const struct paint_scene *s, const struct field *number, const char *detail) {
    struct canvas_rect card = paint_card(s, "Go to line", detail);
    paint_field(s, sheet_field(card), number, true);
}
