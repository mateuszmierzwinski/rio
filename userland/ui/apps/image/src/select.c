/* select — see select.h. */
#include "select.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* A flood under way: the picture, what it is compared with, and the queue of places reached. */
struct flood {
    const uint32_t *px;
    int32_t width, height;
    uint32_t seed, tolerance;
    uint8_t *out;
    int32_t *queue;
    size_t tail;
};

static size_t bytes_of(const struct selection *s) {
    return (size_t)s->width * (size_t)s->height;
}

/* Whether anything at all is selected, counted again after a change. */
static void settle(struct selection *s) {
    s->any = memchr(s->mask, 255, bytes_of(s)) != NULL;
}

bool select_begin(struct selection *s, int32_t width, int32_t height) {
    *s = (struct selection){0};
    if (width <= 0 || height <= 0) {
        return false;
    }
    s->mask = calloc((size_t)width * (size_t)height, 1);
    if (s->mask == NULL) {
        return false;
    }
    s->width = width, s->height = height;
    return true;
}

void select_end(struct selection *s) {
    free(s->mask);
    *s = (struct selection){0};
}

bool select_copy(struct selection *to, const struct selection *from) {
    if (!select_begin(to, from->width, from->height)) {
        return false;
    }
    memcpy(to->mask, from->mask, bytes_of(from));
    to->any = from->any;
    return true;
}

void select_none(struct selection *s) {
    memset(s->mask, 0, bytes_of(s));
    s->any = false;
}

void select_all(struct selection *s) {
    memset(s->mask, 255, bytes_of(s));
    s->any = bytes_of(s) != 0;
}

void select_invert(struct selection *s) {
    if (!s->any) {
        select_all(s);
        return;
    }
    for (size_t i = 0; i < bytes_of(s); i++) {
        s->mask[i] = (uint8_t)~s->mask[i];
    }
    settle(s);
}

/* A shape (255 in, 0 out, the selection's size) put in place of, added to or taken from the selection. */
static void combine(struct selection *s, const uint8_t *shape, enum select_mode mode) {
    size_t n = bytes_of(s);
    if (mode == SELECT_REPLACE) {
        memcpy(s->mask, shape, n);
    }
    for (size_t i = 0; mode == SELECT_ADD && i < n; i++) {
        s->mask[i] |= shape[i];
    }
    for (size_t i = 0; mode == SELECT_SUBTRACT && i < n; i++) {
        s->mask[i] &= (uint8_t)~shape[i];
    }
    settle(s);
}

/* The pixels x0 up to but not x1 of row y set in a shape, clipped to it. */
static void set_span(const struct selection *s, uint8_t *shape, int32_t y, int64_t x0, int64_t x1) {
    x0 = x0 < 0 ? 0 : x0;
    x1 = x1 > s->width ? s->width : x1;
    if (y >= 0 && y < s->height && x1 > x0) {
        memset(shape + (size_t)y * (size_t)s->width + (size_t)x0, 255, (size_t)(x1 - x0));
    }
}

/* The rows a shape between y0 and y1 (both in it) has in the document: the first, and the one after the last. */
static void rows_between(const struct selection *s, int32_t y0, int32_t y1, int32_t *from, int32_t *end) {
    *from = y0 < 0 ? 0 : y0;
    *end = y1 >= s->height ? s->height : y1 + 1;
}

static int32_t least(int32_t a, int32_t b) {
    return a < b ? a : b;
}

static int32_t most(int32_t a, int32_t b) {
    return a > b ? a : b;
}

/* What draws one kind of shape between two corners into a zeroed shape. */
typedef void shape_filled(const struct selection *s, uint8_t *shape, struct draw_point a, struct draw_point b);

static void fill_rect(const struct selection *s, uint8_t *shape, struct draw_point a, struct draw_point b) {
    int32_t from, end;
    rows_between(s, least(a.y, b.y), most(a.y, b.y), &from, &end);
    for (int32_t y = from; y < end; y++) {
        set_span(s, shape, y, least(a.x, b.x), (int64_t)most(a.x, b.x) + 1);
    }
}

static void fill_ellipse(const struct selection *s, uint8_t *shape, struct draw_point a, struct draw_point b) {
    double rx = ((double)most(a.x, b.x) - least(a.x, b.x) + 1.0) / 2.0, ry = ((double)most(a.y, b.y) - least(a.y, b.y) + 1.0) / 2.0;
    double cx = least(a.x, b.x) + rx, cy = least(a.y, b.y) + ry;
    int32_t from, end;
    rows_between(s, least(a.y, b.y), most(a.y, b.y), &from, &end);
    for (int32_t y = from; y < end; y++) {
        double dy = (y + 0.5 - cy) / ry, half = rx * sqrt(dy * dy < 1.0 ? 1.0 - dy * dy : 0.0);
        set_span(s, shape, y, (int64_t)ceil(cx - half - 0.5), (int64_t)floor(cx + half - 0.5) + 1);
    }
}

/* A shape drawn between two corners and combined with the selection. */
static bool select_shape(struct selection *s, shape_filled *fill, struct draw_point a, struct draw_point b,
                         enum select_mode mode) {
    uint8_t *shape = calloc(bytes_of(s), 1);
    if (shape == NULL) {
        return false;
    }
    fill(s, shape, a, b);
    combine(s, shape, mode);
    free(shape);
    return true;
}

bool select_rect(struct selection *s, struct draw_point a, struct draw_point b, enum select_mode mode) {
    return select_shape(s, fill_rect, a, b, mode);
}

bool select_ellipse(struct selection *s, struct draw_point a, struct draw_point b, enum select_mode mode) {
    return select_shape(s, fill_ellipse, a, b, mode);
}

static int by_value(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

/* Where the polygon's sides cross the middle of row y, left to right, into `cross`; how many. */
static size_t crossings(const struct draw_point *corner, size_t n, int32_t y, double *cross) {
    double middle = y + 0.5;
    size_t count = 0;
    for (size_t i = 0; i < n; i++) {
        struct draw_point p = corner[i], q = corner[(i + 1u) % n];
        if ((p.y <= middle) != (q.y <= middle)) {
            cross[count++] = p.x + (middle - p.y) * ((double)q.x - p.x) / ((double)q.y - p.y);
        }
    }
    qsort(cross, count, sizeof *cross, by_value);
    return count;
}

/* The polygon's rows filled into a shape, `cross` being room for n crossings. */
static void fill_polygon(const struct selection *s, uint8_t *shape, const struct draw_point *corner, size_t n,
                         double *cross) {
    int32_t top = corner[0].y, bottom = corner[0].y, from, end;
    for (size_t i = 1; i < n; i++) {
        top = least(top, corner[i].y), bottom = most(bottom, corner[i].y);
    }
    rows_between(s, top, bottom, &from, &end);
    for (int32_t y = from; y < end; y++) {
        size_t count = crossings(corner, n, y, cross);
        for (size_t i = 0; i + 1u < count; i += 2u) {
            double x0 = cross[i] < -1.0 ? -1.0 : cross[i], x1 = cross[i + 1u] > s->width + 1.0 ? s->width + 1.0 : cross[i + 1u];
            set_span(s, shape, y, (int64_t)ceil(x0 - 0.5), (int64_t)ceil(x1 - 0.5));
        }
    }
}

bool select_polygon(struct selection *s, const struct draw_point *corner, size_t n, enum select_mode mode) {
    uint8_t *shape = calloc(bytes_of(s), 1);
    double *cross;
    n = n > SELECT_POINTS_MAX ? SELECT_POINTS_MAX : n;
    cross = shape != NULL ? malloc((n + 1u) * sizeof *cross) : NULL;
    if (cross == NULL) {
        free(shape);
        return false;
    }
    if (n >= 3u) {
        fill_polygon(s, shape, corner, n, cross);
    }
    combine(s, shape, mode);
    free(cross), free(shape);
    return true;
}

static uint32_t apart(uint32_t a, uint32_t b) {
    return a > b ? a - b : b - a;
}

uint32_t select_distance(uint32_t a, uint32_t b) {
    uint32_t furthest = 0;
    if ((a >> 24) == 0 && (b >> 24) == 0) {
        return 0;
    }
    for (unsigned shift = 0; shift < 32u; shift += 8u) {
        uint32_t d = apart((a >> shift) & 0xffu, (b >> shift) & 0xffu);
        furthest = d > furthest ? d : furthest;
    }
    return furthest;
}

/* (x, y) enters the flood when it is in the picture, not yet reached and like the seed. */
static void reach(struct flood *f, int32_t x, int32_t y) {
    size_t i;
    if (x < 0 || y < 0 || x >= f->width || y >= f->height) {
        return;
    }
    i = (size_t)y * (size_t)f->width + (size_t)x;
    if (f->out[i] == 0 && select_distance(f->px[i], f->seed) <= f->tolerance) {
        f->out[i] = 255;
        f->queue[f->tail++] = (int32_t)i;
    }
}

/* The flood run from the places already in the queue until none is left; how many were reached in all. */
static int64_t spread(struct flood *f) {
    for (size_t head = 0; head < f->tail; head++) {
        int32_t x = f->queue[head] % f->width, y = f->queue[head] / f->width;
        reach(f, x - 1, y), reach(f, x + 1, y), reach(f, x, y - 1), reach(f, x, y + 1);
    }
    return (int64_t)f->tail;
}

int64_t select_flood(const uint32_t *px, int32_t width, int32_t height, struct draw_point at, uint32_t tolerance,
                     uint8_t *out) {
    struct flood f = {.px = px, .width = width, .height = height, .tolerance = tolerance, .out = out};
    int64_t reached;
    if (width <= 0 || height <= 0 || at.x < 0 || at.y < 0 || at.x >= width || at.y >= height) {
        return 0;
    }
    f.queue = malloc((size_t)width * (size_t)height * sizeof *f.queue);
    if (f.queue == NULL) {
        return -1;
    }
    f.seed = px[(size_t)at.y * (size_t)width + (size_t)at.x];
    out[(size_t)at.y * (size_t)width + (size_t)at.x] = 0;
    reach(&f, at.x, at.y);
    reached = spread(&f);
    free(f.queue);
    return reached;
}

bool select_wand(struct selection *s, const uint32_t *px, struct draw_point at, uint32_t tolerance,
                 enum select_mode mode) {
    uint8_t *shape = calloc(bytes_of(s), 1);
    bool flooded = shape != NULL && select_flood(px, s->width, s->height, at, tolerance, shape) >= 0;
    if (flooded) {
        combine(s, shape, mode);
    }
    free(shape);
    return flooded;
}

bool select_shift(struct selection *s, int32_t dx, int32_t dy) {
    uint8_t *moved = calloc(bytes_of(s), 1);
    if (moved == NULL) {
        return false;
    }
    for (int32_t y = 0; y < s->height; y++) {
        int64_t to = (int64_t)y + dy;
        for (int32_t x = 0; to >= 0 && to < s->height && x < s->width; x++) {
            if (select_holds(s, x, y)) {
                set_span(s, moved, (int32_t)to, (int64_t)x + dx, (int64_t)x + dx + 1);
            }
        }
    }
    combine(s, moved, SELECT_REPLACE);
    free(moved);
    return true;
}

bool select_holds(const struct selection *s, int32_t x, int32_t y) {
    return x >= 0 && y >= 0 && x < s->width && y < s->height && s->mask[(size_t)y * (size_t)s->width + (size_t)x] != 0;
}

bool select_covers(const struct selection *s, int32_t x, int32_t y) {
    return x >= 0 && y >= 0 && x < s->width && y < s->height &&
           (!s->any || s->mask[(size_t)y * (size_t)s->width + (size_t)x] != 0);
}

/* Whether row y has anything selected between columns x0 and x1 (not in it). */
static bool row_has(const struct selection *s, int32_t y, int32_t x0, int32_t x1) {
    return memchr(s->mask + (size_t)y * (size_t)s->width + (size_t)x0, 255, (size_t)(x1 - x0)) != NULL;
}

/* Whether column x has anything selected between rows y0 and y1 (not in it). */
static bool column_has(const struct selection *s, int32_t x, int32_t y0, int32_t y1) {
    for (int32_t y = y0; y < y1; y++) {
        if (s->mask[(size_t)y * (size_t)s->width + (size_t)x] != 0) {
            return true;
        }
    }
    return false;
}

struct canvas_rect select_bounds(const struct selection *s) {
    int32_t top = 0, bottom = s->height, left = 0, right = s->width;
    if (!s->any) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    while (!row_has(s, top, 0, s->width)) {
        top++;
    }
    while (!row_has(s, bottom - 1, 0, s->width)) {
        bottom--;
    }
    while (!column_has(s, left, top, bottom)) {
        left++;
    }
    while (!column_has(s, right - 1, top, bottom)) {
        right--;
    }
    return (struct canvas_rect){left, top, right - left, bottom - top};
}

struct canvas_rect select_area(const struct selection *s) {
    return s->any ? select_bounds(s) : (struct canvas_rect){0, 0, s->width, s->height};
}
