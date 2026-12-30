#include "shapes.h"

#include <math.h>

#include "effects.h"

#define DEGREES 0.017453292519943295f
#define LINES 4 /* lines looked at in one row of pixels */
#define NOWHERE 1e30f

/* Where a shape lies along the lines of one pixel row: from `left` to `right` on each (left above right: not at all). */
struct spans {
    float left[LINES], right[LINES];
};

canvas_color shape_rgb(uint32_t rgb) {
    return 0xff000000u | (rgb & 0xffffffu);
}

/* An opaque colour at a share of its strength (0 to 255), as the canvas lays colours over others. */
static canvas_color faded(canvas_color color, uint32_t share) {
    uint32_t r = canvas_div255((color >> 16 & 0xffu) * share), g = canvas_div255((color >> 8 & 0xffu) * share);
    return share << 24 | r << 16 | g << 8 | canvas_div255((color & 0xffu) * share);
}

/* Where the polygon lies along the line at height y. */
static void span_at(const struct shape_point *corner, uint32_t n, float y, float *left, float *right) {
    *left = NOWHERE, *right = -NOWHERE;
    for (uint32_t i = 0; i < n; i++) {
        const struct shape_point *a = &corner[i], *b = &corner[(i + 1u) % n];
        if ((a->y <= y) != (b->y <= y)) {
            float x = a->x + (y - a->y) * (b->x - a->x) / (b->y - a->y);
            *left = x < *left ? x : *left;
            *right = x > *right ? x : *right;
        }
    }
}

/* The share of pixel x (0 to 255) that lies inside the spans. */
static uint32_t share_of(const struct spans *s, int32_t x) {
    float inside = 0.0f;
    for (int i = 0; i < LINES; i++) {
        float from = s->left[i] > (float)x ? s->left[i] : (float)x;
        float to = s->right[i] < (float)x + 1.0f ? s->right[i] : (float)x + 1.0f;
        inside += to > from ? to - from : 0.0f;
    }
    return (uint32_t)(inside * 255.0f / LINES + 0.5f);
}

/* The rim's pixels of one row, from `from` up to `to`: each takes the colour by its share. */
static void fill_rim(struct canvas *c, const struct spans *s, int32_t y, int32_t from, int32_t to, canvas_color color) {
    from = from < 0 ? 0 : from;
    to = to > c->width ? c->width : to;
    for (int32_t x = from; x < to; x++) {
        uint32_t share = share_of(s, x);
        if (share > 0) {
            canvas_fill_over(c, (struct canvas_rect){x, y, 1, 1}, faded(color, share > 255u ? 255u : share));
        }
    }
}

/* One row of pixels: the part inside on all its lines in one fill, the rest pixel by pixel. */
static void fill_row(struct canvas *c, const struct shape_point *corner, uint32_t n, int32_t y, canvas_color color) {
    struct spans s;
    float outer_left = NOWHERE, outer_right = -NOWHERE, inner_left = -NOWHERE, inner_right = NOWHERE;
    int32_t first, last, solid_from, solid_to;
    for (int i = 0; i < LINES; i++) {
        span_at(corner, n, (float)y + ((float)i + 0.5f) / LINES, &s.left[i], &s.right[i]);
        outer_left = fminf(outer_left, s.left[i]), outer_right = fmaxf(outer_right, s.right[i]);
        inner_left = fmaxf(inner_left, s.left[i]), inner_right = fminf(inner_right, s.right[i]);
    }
    if (outer_right < outer_left || outer_right < 0.0f || outer_left > (float)c->width) {
        return;
    }
    first = (int32_t)floorf(fmaxf(outer_left, -1.0f)), last = (int32_t)ceilf(fminf(outer_right, (float)c->width + 1.0f));
    solid_from = (int32_t)ceilf(fmaxf(fminf(inner_left, (float)c->width + 1.0f), -1.0f));
    solid_to = (int32_t)floorf(fminf(fmaxf(inner_right, -1.0f), (float)c->width + 1.0f));
    if (solid_to <= solid_from) {
        solid_from = solid_to = last;
    }
    canvas_fill(c, (struct canvas_rect){solid_from, y, solid_to - solid_from, 1}, color);
    fill_rim(c, &s, y, first, solid_from, color);
    fill_rim(c, &s, y, solid_to, last, color);
}

void shape_polygon(struct canvas *c, const struct shape_point *corner, uint32_t n, canvas_color color) {
    float top = NOWHERE, bottom = -NOWHERE;
    int32_t from, to;
    if (n < 3u || n > SHAPES_CORNERS_MAX) {
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        top = fminf(top, corner[i].y), bottom = fmaxf(bottom, corner[i].y);
    }
    if (!(bottom >= 0.0f) || !(top <= (float)c->height)) {
        return;
    }
    from = (int32_t)floorf(fmaxf(top, 0.0f)), to = (int32_t)ceilf(fminf(bottom, (float)c->height));
    for (int32_t y = from; y < to; y++) {
        fill_row(c, corner, n, y, color);
    }
}

void shape_ellipse(struct canvas *c, float x, float y, float rx, float ry, float turn, canvas_color color) {
    struct shape_point corner[SHAPES_CORNERS_MAX];
    float larger = rx > ry ? rx : ry, cs = cosf(turn * DEGREES), sn = sinf(turn * DEGREES);
    uint32_t n = larger < 4.0f ? 12u : larger < 12.0f ? 20u : larger < 30.0f ? 32u : 48u;
    for (uint32_t i = 0; i < n; i++) {
        float angle = ((float)i + 0.5f) * 360.0f / (float)n * DEGREES, ex = rx * cosf(angle), ey = ry * sinf(angle);
        corner[i] = (struct shape_point){x + ex * cs - ey * sn, y + ex * sn + ey * cs};
    }
    shape_polygon(c, corner, n, color);
}

void shape_line(struct canvas *c, float x1, float y1, float x2, float y2, float width, canvas_color color) {
    float length = hypotf(x2 - x1, y2 - y1), half = width / 2.0f;
    float nx = length > 0.0f ? -(y2 - y1) / length * half : 0.0f, ny = length > 0.0f ? (x2 - x1) / length * half : 0.0f;
    const struct shape_point corner[4] = {{x1 + nx, y1 + ny}, {x2 + nx, y2 + ny}, {x2 - nx, y2 - ny}, {x1 - nx, y1 - ny}};
    if (length > 0.0f) {
        shape_polygon(c, corner, 4, color);
    }
    shape_ellipse(c, x1, y1, half, half, 0.0f, color);
    shape_ellipse(c, x2, y2, half, half, 0.0f, color);
}

void shape_arc(struct canvas *c, float x, float y, float radius, float from, float to, float width, canvas_color color) {
    uint32_t pieces = (uint32_t)(fabsf(to - from) / 12.0f) + 2u;
    float px = x + radius * sinf(from * DEGREES), py = y - radius * cosf(from * DEGREES);
    for (uint32_t i = 1; i <= pieces; i++) {
        float angle = (from + (to - from) * (float)i / (float)pieces) * DEGREES;
        float qx = x + radius * sinf(angle), qy = y - radius * cosf(angle);
        shape_line(c, px, py, qx, qy, width, color);
        px = qx, py = qy;
    }
}

/* A point `radius` from (x, y) at an angle in degrees, clockwise from up. */
static struct shape_point around(float x, float y, float radius, float degrees) {
    return (struct shape_point){x + radius * sinf(degrees * DEGREES), y - radius * cosf(degrees * DEGREES)};
}

void shape_star(struct canvas *c, float x, float y, float radius, canvas_color color) {
    for (uint32_t i = 0; i < 5u; i++) {
        float tip = (float)i * 72.0f;
        struct shape_point a = around(x, y, radius, tip), b = around(x, y, radius * 0.4f, tip + 108.0f),
                           d = around(x, y, radius * 0.4f, tip + 252.0f);
        const float xy[6] = {a.x, a.y, b.x, b.y, d.x, d.y};
        canvas_triangle(c, xy, color);
    }
}
