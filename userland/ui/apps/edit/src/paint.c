#include "paint.h"

#include <math.h>
#include <string.h>

#include "effects.h"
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

/* What the text is drawn with: the canvas over its rectangle, and the rows and selection to draw. */
struct pen {
    const struct paint_scene *scene;
    struct canvas area;
    int32_t from, to; /* page rows */
    uint32_t selected_from, selected_to;
};

struct paint_layout paint_layout(int32_t width, int32_t height) {
    int32_t text_h = height - TEXT_TOP - PAINT_STATUS_H;
    return (struct paint_layout){
        .text = {0, TEXT_TOP, width - PAINT_SCROLL_W, text_h},
        .bar = {width - PAINT_SCROLL_W, TEXT_TOP + 2, PAINT_SCROLL_W - 3, text_h - 4},
        .status = {0, height - PAINT_STATUS_H, width, PAINT_STATUS_H},
    };
}

float paint_page_width(const struct paint_layout *l) {
    int32_t width = l->text.w - PAINT_GUTTER - MARGIN;
    return (float)(width > 40 ? width : 40);
}

static struct paint_layout layout_of(const struct paint_scene *s) {
    return paint_layout(s->window->width, s->window->height);
}

struct scrollbar paint_scrollbar_of(const struct paint_scene *s) {
    struct paint_layout l = layout_of(s);
    return (struct scrollbar){.track = l.bar.h, .total = view_height(s->view), .shown = l.text.h, .at = s->scroll};
}

/* ── inks ──────────────────────────────────────────────────────────────── */

/* An ink's colour, by day and on dark glass. */
static canvas_color ink_colour(uint8_t ink) {
    static const uint8_t rgb[INKS][2][3] = {
        [INK_EMPH] = {{150, 70, 10}, {245, 180, 110}},
        [INK_LINK] = {{25, 95, 200}, {125, 175, 255}},
        [INK_BULLET] = {{195, 45, 90}, {255, 135, 160}},
        [INK_CODE] = {{15, 105, 85}, {125, 225, 190}},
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

/* A row's ground: a code block's tint from edge to edge, a quote's fainter one with its bar in the gutter. */
static void paint_ground(struct pen *p, const struct view_line *line, int32_t y) {
    struct canvas_rect row = {0, y, p->area.width, line->row_height};
    if (line->md.kind == MD_CODE || line->md.kind == MD_FENCE) {
        canvas_fill_over(&p->area, row, tint(22));
    } else if (line->md.quote != 0) {
        canvas_fill_over(&p->area, row, tint(10));
        canvas_fill_over(&p->area, (struct canvas_rect){3, y, 3, line->row_height}, accent(150));
    }
}

/* The part of the selection that lies in a row, and a little past its end when the selection goes on to the next. */
static void paint_selection(struct pen *p, const struct view_line *line, uint32_t row, int32_t y) {
    uint32_t start = buffer_line_start(p->scene->view->text, line->index);
    uint32_t row_from = start + line->row[row].start, row_to = start + line->row[row].end;
    uint32_t from = p->selected_from > row_from ? p->selected_from : row_from;
    uint32_t to = p->selected_to < row_to ? p->selected_to : row_to;
    bool begins_after = row + 1u == line->rows ? p->selected_from > row_to : p->selected_from >= row_to;
    float x0, x1;
    if (p->selected_from == p->selected_to || p->selected_to <= row_from || begins_after) {
        return;
    }
    x0 = wrap_x(&line->wrap, line->row[row], from - start);
    x1 = wrap_x(&line->wrap, line->row[row], to - start) + (p->selected_to > row_to ? (float)NEWLINE_W : 0.0f);
    canvas_fill_over(&p->area, (struct canvas_rect){PAINT_GUTTER + (int32_t)lroundf(x0), y, (int32_t)lroundf(x1 - x0), line->row_height},
                     accent(90));
}

/* One piece: its own ground when it is a code span, then its words in its style's font and ink. */
static void paint_piece(struct pen *p, const struct view_line *line, const struct view_piece *piece, int32_t y) {
    char words[VIEW_PIECE_BYTES + 1u];
    uint32_t n = piece->end - piece->start;
    int32_t x = PAINT_GUTTER + (int32_t)lroundf(piece->x);
    if (piece->style.tinted) {
        canvas_round_rect(&p->area, (struct canvas_rect){x - 1, y + 3, (int32_t)ceilf(piece->width) + 2, line->row_height - 6}, 3, tint(26));
    }
    if (piece->tab || n > VIEW_PIECE_BYTES) {
        return;
    }
    memcpy(words, line->text + piece->start, n);
    words[n] = '\0';
    (void)canvas_text(&p->area, faces_font(p->scene->faces, piece->style), x, y + line->baseline, style_px(piece->style), words,
                      ink_colour(piece->style.ink));
}

/* A rule's line, from after its characters to the page's edge, at the row's middle. */
static void paint_rule(struct pen *p, const struct view_line *line, int32_t y) {
    int32_t x = PAINT_GUTTER + (int32_t)wrap_x(&line->wrap, line->row[0], line->n) + 8;
    canvas_fill_over(&p->area, (struct canvas_rect){x, y + line->row_height / 2, p->area.width - MARGIN - x, 1}, look_grey());
}

/* Row `row` of a laid-out line, its top at `y` of the text's rectangle. */
static void paint_row(struct pen *p, const struct view_line *line, uint32_t row, int32_t y) {
    struct view_piece piece[PIECES];
    uint32_t count;
    paint_ground(p, line, y);
    paint_selection(p, line, row, y);
    count = view_pieces(p->scene->view, line, row, piece, PIECES);
    for (uint32_t i = 0; i < count; i++) {
        paint_piece(p, line, &piece[i], y);
    }
    if (line->md.kind == MD_RULE && row == 0) {
        paint_rule(p, line, y);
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
    struct canvas_rect bar = {PAINT_GUTTER + (int32_t)lroundf(place.x) - 1, place.y - p->scene->scroll + 2, 2, place.height - 4};
    if (place.y < p->to && place.y + place.height > p->from) {
        canvas_fill_over(&p->area, bar, look_ink());
    }
}

/* The pen for a scene: the canvas over the text's rectangle, and the rows asked for cut to those that show. */
static struct pen pen_for(const struct paint_scene *s, int32_t from, int32_t to) {
    struct paint_layout l = layout_of(s);
    struct canvas_rect r = canvas_clip(s->window, l.text);
    struct pen p = {.scene = s, .from = from > s->scroll ? from : s->scroll, .to = to < s->scroll + r.h ? to : s->scroll + r.h};
    p.area = (struct canvas){.px = s->window->px + (size_t)r.y * (size_t)s->window->stride + (size_t)r.x,
                             .width = r.w, .height = r.h, .stride = s->window->stride};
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
    for (uint32_t index = view_line_at(s->view, p.from); index < lines; index++) {
        const struct view_line *line = view_line(s->view, index);
        if (line->top >= p.to) {
            break;
        }
        paint_line(&p, line);
    }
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

/* One of the sheet's buttons: the one that saves in the accent, the others plain. */
static void paint_answer(const struct paint_scene *s, struct canvas_rect card, enum sheet_answer answer) {
    struct canvas_rect b = sheet_button(card, answer);
    const struct canvas_font *font = &s->faces->ui;
    const char *label = sheet_label(answer);
    bool chief = answer == SHEET_SAVE;
    canvas_round_rect(s->window, b, 8, chief ? accent(255) : tint(30));
    (void)canvas_text(s->window, font, b.x + (b.w - canvas_text_width(font, UI_PX, label)) / 2, b.y + 20, UI_PX, label,
                      chief ? canvas_rgba(255, 255, 255, 255) : look_ink());
}

void paint_sheet(const struct paint_scene *s, const char *question, const char *detail) {
    struct canvas_rect card = sheet_card(s->window->width, s->window->height, UI_CONTENT_TOP);
    struct canvas_rect content = {0, UI_CONTENT_TOP, s->window->width, s->window->height - UI_CONTENT_TOP};
    canvas_fill_over(s->window, content, canvas_rgba(0, 0, 0, 70));
    canvas_round_rect(s->window, card, 12, look_glass(245));
    (void)canvas_text(s->window, &s->faces->ui, card.x + 20, card.y + 36, 15.0f, question, look_ink());
    (void)canvas_text(s->window, &s->faces->ui, card.x + 20, card.y + 62, UI_PX, detail, look_grey());
    for (int answer = SHEET_SAVE; answer < SHEET_ANSWERS; answer++) {
        paint_answer(s, card, (enum sheet_answer)answer);
    }
}
