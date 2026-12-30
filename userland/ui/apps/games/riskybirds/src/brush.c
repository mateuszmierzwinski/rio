#include "brush.h"

#include "effects.h"

static uint64_t operations;

uint64_t brush_operations(void) {
    return operations;
}

canvas_color brush_colour(struct palette_rgb colour, uint8_t alpha) {
    return canvas_rgba(colour.r, colour.g, colour.b, alpha);
}

void brush_fill(struct canvas *c, struct canvas_rect r, canvas_color colour) {
    operations++;
    canvas_fill(c, r, colour);
}

void brush_over(struct canvas *c, struct canvas_rect r, canvas_color colour) {
    operations++;
    canvas_fill_over(c, r, colour);
}

void brush_round(struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color colour) {
    operations++;
    canvas_round_rect(c, r, radius, colour);
}

void brush_triangle(struct canvas *c, const float xy[6], canvas_color colour) {
    operations++;
    canvas_triangle(c, xy, colour);
}

void brush_copy(struct canvas *c, int32_t x, int32_t y, const struct canvas *from, struct canvas_rect part) {
    operations++;
    canvas_copy(c, x, y, from, part);
}

int32_t brush_text(struct canvas *c, const struct canvas_font *font, int32_t x, int32_t y, float px, const char *words,
                   canvas_color colour) {
    operations++;
    return canvas_text(c, font, x, y, px, words, colour);
}

void brush_disc(struct canvas *c, int32_t x, int32_t y, int32_t radius, canvas_color colour) {
    brush_round(c, (struct canvas_rect){x - radius, y - radius, 2 * radius, 2 * radius}, radius, colour);
}

int32_t brush_band_rows(int32_t width) {
    int32_t rows = width > 0 ? BRUSH_SLIVERS / width : BRUSH_BAND_MOST;
    return rows < BRUSH_BAND_LEAST ? BRUSH_BAND_LEAST : (rows > BRUSH_BAND_MOST ? BRUSH_BAND_MOST : rows);
}

int32_t brush_bands(int32_t height, int32_t width) {
    return height <= 0 ? 0 : (height + brush_band_rows(width) - 1) / brush_band_rows(width);
}

int32_t brush_slope_at(int32_t apex, int32_t foot, int32_t rows, int32_t height) {
    if (height <= 0 || rows >= height) {
        return foot;
    }
    return rows <= 0 ? apex : apex + (foot - apex) * rows / height;
}

/* One slope of one band: the thin triangle between the slope and the upright line under its upper end. */
static void slope_of_a_band(struct canvas *c, int32_t upper, int32_t lower, int32_t y0, int32_t y1, canvas_color colour) {
    const float sliver[6] = {(float)upper, (float)y0, (float)lower, (float)y1, (float)upper, (float)y1};
    if (upper != lower) {
        brush_triangle(c, sliver, colour);
    }
}

/* The rows of a peak from `rows` below its top to `below`: the inside in rectangles, a sliver for each slope. */
static void band_of_a_peak(struct canvas *c, const struct brush_peak *p, int32_t rows, int32_t below, const canvas_color side[2]) {
    int32_t height = p->base - p->top, y0 = p->top + rows, y1 = p->top + below;
    int32_t l0 = brush_slope_at(p->apex, p->left, rows, height), l1 = brush_slope_at(p->apex, p->left, below, height);
    int32_t r0 = brush_slope_at(p->apex, p->right, rows, height), r1 = brush_slope_at(p->apex, p->right, below, height);
    slope_of_a_band(c, l0, l1, y0, y1, side[0]);
    slope_of_a_band(c, r0, r1, y0, y1, side[1]);
    if (side[0] == side[1]) {
        brush_over(c, (struct canvas_rect){l0, y0, r0 - l0, y1 - y0}, side[0]);
        return;
    }
    brush_over(c, (struct canvas_rect){l0, y0, p->apex - l0, y1 - y0}, side[0]);
    brush_over(c, (struct canvas_rect){p->apex, y0, r0 - p->apex, y1 - y0}, side[1]);
}

void brush_peak_part(struct canvas *c, const struct brush_peak *peak, int32_t from, int32_t to, canvas_color left,
                     canvas_color right) {
    const canvas_color side[2] = {left, right};
    int32_t height = peak->base - peak->top, band = brush_band_rows(peak->right - peak->left);
    from = from < 0 ? 0 : from;
    to = to > height ? height : to;
    if (peak->right <= peak->left) {
        return;
    }
    for (int32_t rows = from; rows < to; rows += band) {
        band_of_a_peak(c, peak, rows, rows + band < to ? rows + band : to, side);
    }
}

void brush_peak(struct canvas *c, const struct brush_peak *peak, canvas_color left, canvas_color right) {
    brush_peak_part(c, peak, 0, peak->base - peak->top, left, right);
}
