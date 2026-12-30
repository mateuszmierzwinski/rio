#include "draw.h"

#include "effects.h"
#include "look.h"

#define TRACK (look_dark() ? 0xff48546cu : 0xffe6e9f2u)
#define EDGE canvas_rgba(120, 135, 150, 90)
#define CHOSEN canvas_rgba(60, 130, 210, 70)
#define CHART_FILL canvas_rgba(110, 100, 200, 60)
#define LABEL_W 46 /* a chart's labels left of it */
#define THUMB_W 6

canvas_color draw_accent(void) {
    return look_dark() ? 0xffa99cf0u : 0xff6f5fc0u;
}

canvas_color draw_card(void) {
    return look_dark() ? 0xff222a3cu : 0xfffbfcfeu;
}

void draw_text(const struct draw *d, int32_t x, int32_t y, float px, const char *text, canvas_color ink) {
    canvas_text(d->canvas, d->font, x, y, px, text, ink);
}

void draw_text_right(const struct draw *d, int32_t right, int32_t y, float px, const char *text, canvas_color ink) {
    draw_text(d, right - canvas_text_width(d->font, px, text), y, px, text, ink);
}

/* A one-pixel frame round r. */
static void frame(const struct draw *d, struct canvas_rect r) {
    canvas_fill_over(d->canvas, (struct canvas_rect){r.x, r.y, r.w, 1}, EDGE);
    canvas_fill_over(d->canvas, (struct canvas_rect){r.x, r.y + r.h - 1, r.w, 1}, EDGE);
    canvas_fill_over(d->canvas, (struct canvas_rect){r.x, r.y + 1, 1, r.h - 2}, EDGE);
    canvas_fill_over(d->canvas, (struct canvas_rect){r.x + r.w - 1, r.y + 1, 1, r.h - 2}, EDGE);
}

struct canvas_rect draw_group(const struct draw *d, struct canvas_rect r, const char *title) {
    struct canvas_rect box = {r.x, r.y + 20, r.w, r.h - 20};
    draw_text(d, r.x, r.y + 14, 14.0f, title, draw_accent());
    frame(d, box);
    return (struct canvas_rect){box.x + 8, box.y + 6, box.w - 16, box.h - 12};
}

void draw_bar(const struct draw *d, struct canvas_rect r, uint32_t permille) {
    int32_t filled = (int32_t)((int64_t)r.w * (permille > 1000u ? 1000 : (int32_t)permille) / 1000);
    canvas_round_rect(d->canvas, r, 3, TRACK);
    if (filled > 0) {
        canvas_round_rect(d->canvas, (struct canvas_rect){r.x, r.y, filled < 6 ? 6 : filled, r.h}, 3, draw_accent());
    }
}

/* The chart's grid: its frame and three lines across. */
static void chart_grid(const struct draw *d, struct canvas_rect plot) {
    frame(d, plot);
    for (int32_t i = 1; i < 4; i++) {
        canvas_fill_over(d->canvas, (struct canvas_rect){plot.x + 1, plot.y + plot.h * i / 4, plot.w - 2, 1},
                         canvas_rgba(120, 135, 150, 40));
    }
}

void draw_chart(const struct draw *d, struct canvas_rect r, const struct pages_history *h, uint16_t top,
                const char *upper, const char *lower) {
    struct canvas_rect plot = {r.x + LABEL_W, r.y, r.w - LABEL_W, r.h};
    int32_t step = (plot.w - 2) / (int32_t)PAGES_HISTORY > 0 ? (plot.w - 2) / (int32_t)PAGES_HISTORY : 1;
    chart_grid(d, plot);
    draw_text_right(d, plot.x - 6, plot.y + 11, 12.0f, upper, look_grey());
    draw_text_right(d, plot.x - 6, plot.y + plot.h - 2, 12.0f, lower, look_grey());
    for (uint32_t i = 0; i < h->count && top > 0; i++) {
        int32_t value = h->value[i] > top ? top : h->value[i];
        int32_t tall = (plot.h - 2) * value / top;
        int32_t x = plot.x + 1 + (int32_t)i * step;
        canvas_fill_over(d->canvas, (struct canvas_rect){x, plot.y + plot.h - 1 - tall, step, tall}, CHART_FILL);
        canvas_fill(d->canvas, (struct canvas_rect){x, plot.y + plot.h - 2 - tall, step, 2}, draw_accent());
    }
}

uint32_t draw_table_fits(struct canvas_rect r) {
    return r.h > DRAW_HEAD ? (uint32_t)((r.h - DRAW_HEAD) / DRAW_ROW) : 0;
}

uint32_t draw_table_row_at(struct canvas_rect r, int32_t y, uint32_t first) {
    int32_t top = r.y + DRAW_HEAD;
    if (y < top || y >= top + (int32_t)draw_table_fits(r) * DRAW_ROW) {
        return DRAW_NO_ROW;
    }
    return first + (uint32_t)((y - top) / DRAW_ROW);
}

/* Where column `i` of the table begins in r, the thumb's room left out; `i` = columns: its end. */
static int32_t column_x(struct canvas_rect r, const struct pages_table *t, uint32_t i) {
    int32_t whole = 0, before = 0;
    for (uint32_t k = 0; k < t->columns; k++) {
        whole += t->column[k].share;
        before += k < i ? t->column[k].share : 0;
    }
    return r.x + 12 + (int32_t)((int64_t)(r.w - 24 - THUMB_W) * before / (whole > 0 ? whole : 1));
}

/* One line of cells (the titles, or a row) with its baseline at y. */
static void table_line(const struct draw *d, struct canvas_rect r, const struct pages_table *t, int32_t y,
                       const char *const *text, float px, canvas_color ink) {
    for (uint32_t i = 0; i < t->columns; i++) {
        if (t->column[i].number) {
            draw_text_right(d, column_x(r, t, i + 1u) - 14, y, px, text[i], ink);
        } else {
            draw_text(d, column_x(r, t, i), y, px, text[i], ink);
        }
    }
}

uint32_t draw_table_column_at(struct canvas_rect r, const struct pages_table *t, int32_t x, int32_t y) {
    if (y < r.y || y >= r.y + DRAW_HEAD) {
        return DRAW_NO_ROW;
    }
    for (uint32_t i = 0; i < t->columns; i++) {
        if (x >= column_x(r, t, i) - 6 && x < column_x(r, t, i + 1u) - 6) {
            return i;
        }
    }
    return DRAW_NO_ROW;
}

/* The mark beside the title of the column the rows are sorted by: a small
 * triangle, its point down for the column's own way and up against it. */
static void sort_mark(const struct draw *d, struct canvas_rect r, const struct pages_table *t) {
    float x, y = (float)r.y + 15.0f, tip;
    if (t->sorted >= t->columns) {
        return;
    }
    x = t->column[t->sorted].number ? (float)column_x(r, t, t->sorted + 1u) - 9.0f
                                    : (float)(column_x(r, t, t->sorted) + canvas_text_width(d->font, 16.0f, t->column[t->sorted].title)) + 10.0f;
    tip = t->sorted_reversed ? -4.0f : 4.0f;
    canvas_triangle(d->canvas, (float[6]){x - 4.0f, y - tip, x + 4.0f, y - tip, x, y + tip}, draw_accent());
}

static void table_thumb(const struct draw *d, struct canvas_rect r, const struct pages_table *t, uint32_t first) {
    uint32_t fits = draw_table_fits(r);
    int32_t track = r.h - DRAW_HEAD - 8;
    if (t->rows <= fits || fits == 0) {
        return;
    }
    canvas_round_rect(d->canvas,
                      (struct canvas_rect){r.x + r.w - THUMB_W - 4, r.y + DRAW_HEAD + 4 + (int32_t)((int64_t)track * first / t->rows),
                                           THUMB_W, (int32_t)((int64_t)track * fits / t->rows)},
                      3, canvas_rgba(120, 125, 160, 200));
}

void draw_table(const struct draw *d, struct canvas_rect r, const struct pages_table *t, uint32_t first, uint32_t chosen) {
    const char *text[PAGES_COLUMNS];
    uint32_t fits = draw_table_fits(r);
    for (uint32_t i = 0; i < t->columns; i++) {
        text[i] = t->column[i].title;
    }
    table_line(d, r, t, r.y + 21, text, 16.0f, draw_accent());
    sort_mark(d, r, t);
    for (uint32_t row = first; row < t->rows && row < first + fits; row++) {
        int32_t y = r.y + DRAW_HEAD + (int32_t)(row - first) * DRAW_ROW;
        if (row == chosen) {
            canvas_round_rect(d->canvas, (struct canvas_rect){r.x + 6, y, r.w - 12 - THUMB_W - 4, DRAW_ROW}, 5, CHOSEN);
        }
        for (uint32_t i = 0; i < t->columns; i++) {
            text[i] = t->cell[row][i];
        }
        table_line(d, r, t, y + 16, text, 14.0f, look_ink());
    }
    table_thumb(d, r, t, first);
}
