#include "render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "draw.h"
#include "effects.h"

#define HEAD_LEAST 12 /* an arrow's head is never shorter, in pixels */

int32_t render_arrow_head_length(int32_t size) {
    int32_t length = size > DRAW_SIZE_MAX ? DRAW_SIZE_MAX * 4 : size > 0 ? size * 4 : 0; /* as thick as paint's widest pen at the most */
    return length < HEAD_LEAST ? HEAD_LEAST : length;
}

bool render_arrow_head(struct geom_point tail, struct geom_point head, int32_t size, float xy[6]) {
    float dx = (float)head.x - (float)tail.x, dy = (float)head.y - (float)tail.y;
    float distance = sqrtf(dx * dx + dy * dy), length = (float)render_arrow_head_length(size), half = length * 0.5f;
    float back_x, back_y;
    if (distance < 1.0f) {
        return false;
    }
    dx /= distance, dy /= distance;
    back_x = (float)head.x - dx * length, back_y = (float)head.y - dy * length;
    xy[0] = (float)head.x, xy[1] = (float)head.y;
    xy[2] = back_x - dy * half, xy[3] = back_y + dx * half;
    xy[4] = back_x + dy * half, xy[5] = back_y - dx * half;
    return true;
}

canvas_color render_contrast(canvas_color colour) {
    uint32_t light = ((colour >> 16 & 0xffu) * 3u + (colour >> 8 & 0xffu) * 6u + (colour & 0xffu)) / 10u;
    return light >= 128u ? 0xff000000u : 0xffffffffu;
}

void render_label_size(const struct canvas_font *font, int32_t px, const char *text, int32_t *width, int32_t *height) {
    int32_t line = px < 1 ? 1 : px;
    *height = line + line / 4;
    *width = font != NULL ? canvas_text_width(font, (float)line, text) : (int32_t)strlen(text) * (line / 2 + 1);
}

static struct draw_point moved(struct geom_point p, int32_t dx, int32_t dy) {
    return (struct draw_point){p.x - dx, p.y - dy};
}

/* A stroke's lines with the mark's thickness, in a colour, the picture's (dx, dy) at the canvas's corner. */
static void stroke(struct canvas *c, const struct mark *k, canvas_color colour, int32_t dx, int32_t dy) {
    const struct draw_pen pen = {k->size, colour, false};
    if (k->points == 1) {
        draw_stamp(c, moved(k->point[0], dx, dy), &pen);
    }
    for (uint32_t i = 1; i < k->points; i++) {
        draw_line(c, moved(k->point[i - 1u], dx, dy), moved(k->point[i], dx, dy), &pen);
    }
}

/* The part of the canvas a stroke can touch. */
static struct canvas_rect stroke_bounds(const struct canvas *c, const struct mark *k) {
    struct canvas_rect all = {0, 0, 0, 0};
    for (uint32_t i = 0; i < k->points; i++) {
        all = draw_union(all, draw_bounds(c, moved(k->point[i], 0, 0), moved(k->point[i], 0, 0), k->size));
    }
    return all;
}

static void highlight(struct canvas *c, const struct mark *k) {
    struct canvas_rect at = stroke_bounds(c, k);
    struct canvas layer = {NULL, at.w, at.h, at.w};
    if (at.w <= 0 || at.h <= 0) {
        return;
    }
    layer.px = calloc((size_t)at.w * (size_t)at.h, 4u);
    if (layer.px == NULL) {
        return; /* no memory: this stroke is left out, the others still show */
    }
    stroke(&layer, k, k->colour, at.x, at.y);
    canvas_draw(c, at.x, at.y, &layer, (struct canvas_rect){0, 0, at.w, at.h}, RENDER_HIGHLIGHT_OPACITY);
    free(layer.px);
}

/* The shaft up to where the head begins, then the head. */
static void arrow(struct canvas *c, const struct mark *k) {
    const struct draw_pen pen = {k->size, k->colour, false};
    float xy[6];
    struct geom_point neck;
    if (!render_arrow_head(k->a, k->b, k->size, xy)) {
        return;
    }
    neck = (struct geom_point){(int32_t)lroundf((xy[2] + xy[4]) * 0.5f), (int32_t)lroundf((xy[3] + xy[5]) * 0.5f)};
    if (hypotf((float)k->b.x - (float)k->a.x, (float)k->b.y - (float)k->a.y) > (float)render_arrow_head_length(k->size)) {
        draw_line(c, moved(k->a, 0, 0), moved(neck, 0, 0), &pen);
    }
    canvas_triangle(c, xy, k->colour);
}

/* The words once in the contrast shade a little to every side, then in the label's colour over that. */
static void label(struct canvas *c, const struct mark *k, const struct canvas_font *font) {
    int32_t line = k->size < 1 ? 1 : k->size, thin = line / 16 + 1, baseline = k->a.y + line;
    canvas_color around = render_contrast(k->colour);
    if (font == NULL) {
        return;
    }
    for (int32_t side = 0; side < 9; side++) {
        if (side != 4) {
            (void)canvas_text(c, font, k->a.x + (side % 3 - 1) * thin, baseline + (side / 3 - 1) * thin, (float)line, k->text, around);
        }
    }
    (void)canvas_text(c, font, k->a.x, baseline, (float)line, k->text, k->colour);
}

void render_mark(struct canvas *c, const struct mark *k, const struct canvas_font *font) {
    const struct draw_pen pen = {k->size, k->colour, false};
    switch (k->kind) {
    case MARK_PEN:
        stroke(c, k, k->colour, 0, 0);
        break;
    case MARK_HIGHLIGHT:
        highlight(c, k);
        break;
    case MARK_ARROW:
        arrow(c, k);
        break;
    case MARK_BOX:
        draw_rect(c, moved(k->a, 0, 0), moved(k->b, 0, 0), &pen);
        break;
    default:
        label(c, k, font);
        break;
    }
}

void render_marks(struct canvas *c, const struct marks *m, const struct canvas_font *font) {
    for (uint32_t i = 0; i < m->count; i++) {
        if (!m->mark[i].erased) {
            render_mark(c, &m->mark[i], font);
        }
    }
}

void render_open(struct canvas *c, const struct marks *m, const struct canvas_font *font) {
    const struct mark *k = marks_open(m);
    if (k == NULL) {
        return;
    }
    render_mark(c, k, font);
    if (k->kind == MARK_LABEL) {
        int32_t line = k->size < 1 ? 1 : k->size, wide = line / 12 + 2;
        canvas_fill(c, (struct canvas_rect){k->a.x + k->b.x + 1, k->a.y, wide + 2, line + line / 4}, render_contrast(k->colour));
        canvas_fill(c, (struct canvas_rect){k->a.x + k->b.x + 2, k->a.y + 1, wide, line + line / 4 - 2}, k->colour);
    }
}
