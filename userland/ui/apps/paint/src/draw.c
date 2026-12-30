#include "draw.h"

#include <math.h>
#include <stdlib.h>

/* A run of whole numbers, both ends in it; none when first is past last. */
struct draw_range {
    int64_t first, last;
};

static int64_t least(int64_t a, int64_t b) {
    return a < b ? a : b;
}

static int64_t most(int64_t a, int64_t b) {
    return a > b ? a : b;
}

static bool is_empty(struct draw_range r) {
    return r.first > r.last;
}

/* The part of a run that lies within `reach` of 0 .. extent - 1. */
static struct draw_range within(struct draw_range r, int64_t extent, int64_t reach) {
    return (struct draw_range){most(r.first, -reach), least(r.last, extent - 1 + reach)};
}

static int32_t tip_of(const struct draw_pen *pen) {
    return pen->size < 1 ? 1 : pen->size > DRAW_SIZE_MAX ? DRAW_SIZE_MAX : pen->size;
}

/* The pixels of row y from column `run.first` to `run.last` set, those outside the picture left out. */
static void fill_span(struct canvas *c, int64_t y, struct draw_range run, canvas_color color) {
    uint32_t *row;
    if (y < 0 || y >= c->height) {
        return;
    }
    run = within(run, c->width, 0);
    row = c->px + (size_t)y * (size_t)c->stride;
    for (int64_t x = run.first; x <= run.last; x++) {
        row[x] = color;
    }
}

/* How many columns a disc `across` pixels wide leaves empty at each end of its row `row` (0 its top). */
static int32_t disc_inset(int32_t across, int32_t row) {
    int32_t v = 2 * row - (across - 1), inset = 0;
    while ((2 * inset - (across - 1)) * (2 * inset - (across - 1)) + v * v > across * across) {
        inset++;
    }
    return inset;
}

/* draw_stamp at a point that may be past what an int32_t holds (a line's steps are worked out wider). */
static void stamp_at(struct canvas *c, int64_t x, int64_t y, const struct draw_pen *pen) {
    int32_t across = tip_of(pen);
    int64_t left = x - across / 2, top = y - across / 2;
    for (int32_t row = 0; row < across; row++) {
        int32_t inset = disc_inset(across, row);
        fill_span(c, top + row, (struct draw_range){left + inset, left + across - 1 - inset}, pen->color);
    }
}

void draw_stamp(struct canvas *c, struct draw_point at, const struct draw_pen *pen) {
    stamp_at(c, at.x, at.y, pen);
}

/* step x delta / steps, to the nearest whole number, a half away from zero.
 * The product of two 33-bit numbers is wider than 64 bits. */
static int64_t along(int64_t step, int64_t delta, int64_t steps) {
    __int128 twice = (__int128)2 * step * delta;
    return (int64_t)((twice + (twice >= 0 ? steps : -steps)) / (2 * (__int128)steps));
}

/* Which of a line's steps along its longer axis, from `from` to `to`, come within `reach` of 0 .. extent - 1. */
static struct draw_range steps_in_reach(int64_t from, int64_t to, int64_t extent, int64_t reach) {
    int64_t low = -reach, high = extent - 1 + reach;
    struct draw_range steps = to >= from ? (struct draw_range){low - from, high - from} : (struct draw_range){from - high, from - low};
    return (struct draw_range){most(steps.first, 0), least(steps.last, llabs(to - from))};
}

void draw_line(struct canvas *c, struct draw_point a, struct draw_point b, const struct draw_pen *pen) {
    int64_t dx = (int64_t)b.x - a.x, dy = (int64_t)b.y - a.y;
    bool steep = llabs(dy) > llabs(dx);
    int64_t steps = steep ? llabs(dy) : llabs(dx);
    struct draw_range seen = steep ? steps_in_reach(a.y, b.y, c->height, tip_of(pen)) : steps_in_reach(a.x, b.x, c->width, tip_of(pen));
    if (steps == 0) {
        stamp_at(c, a.x, a.y, pen);
        return;
    }
    for (int64_t i = seen.first; i <= seen.last; i++) {
        stamp_at(c, a.x + along(i, dx, steps), a.y + along(i, dy, steps), pen);
    }
}

/* Two corners made the top left and the bottom right of their box. */
static void in_order(struct draw_point *a, struct draw_point *b) {
    struct draw_point low = {a->x < b->x ? a->x : b->x, a->y < b->y ? a->y : b->y};
    struct draw_point high = {a->x > b->x ? a->x : b->x, a->y > b->y ? a->y : b->y};
    *a = low, *b = high;
}

void draw_rect(struct canvas *c, struct draw_point a, struct draw_point b, const struct draw_pen *pen) {
    struct draw_range rows;
    in_order(&a, &b);
    rows = within((struct draw_range){a.y, b.y}, c->height, 0);
    for (int64_t y = rows.first; pen->filled && y <= rows.last; y++) {
        fill_span(c, y, (struct draw_range){a.x, b.x}, pen->color);
    }
    draw_line(c, a, (struct draw_point){b.x, a.y}, pen);
    draw_line(c, (struct draw_point){a.x, b.y}, b, pen);
    draw_line(c, a, (struct draw_point){a.x, b.y}, pen);
    draw_line(c, (struct draw_point){b.x, a.y}, b, pen);
}

/* The columns of row y inside the ellipse that fills the box low .. high;
 * none for a row outside the box. A pixel is inside when its centre is, and
 * the columns at the ellipse's own middle always are, so that the first and
 * last rows of a narrow one are not left empty. */
static struct draw_range ellipse_row(struct draw_point low, struct draw_point high, int64_t y) {
    double wide = (double)high.x - low.x + 1.0, tall = (double)high.y - low.y + 1.0;
    double middle = (double)low.x + high.x; /* twice the centre's x */
    double up = (2.0 * (double)y - ((double)low.y + high.y)) / tall;
    double reach;
    if (y < low.y || y > high.y) {
        return (struct draw_range){1, 0};
    }
    reach = fmax(1.0, wide * sqrt(1.0 - up * up));
    return (struct draw_range){(int64_t)ceil((middle - reach) / 2.0), (int64_t)floor((middle + reach) / 2.0)};
}

/* The pen put down on each column of a run of row y, as far as it can reach the picture. */
static void stroke_run(struct canvas *c, int64_t y, struct draw_range run, const struct draw_pen *pen) {
    run = within(run, c->width, tip_of(pen));
    for (int64_t x = run.first; x <= run.last; x++) {
        stamp_at(c, x, y, pen);
    }
}

/* The outline's part of row y: the row's columns that are not also inside in
 * the rows above and below with a column to spare on each side. */
static void ellipse_edge_row(struct canvas *c, struct draw_point low, struct draw_point high, int64_t y, const struct draw_pen *pen) {
    struct draw_range row = ellipse_row(low, high, y), above = ellipse_row(low, high, y - 1), below = ellipse_row(low, high, y + 1);
    struct draw_range inner = {most(row.first + 1, most(above.first, below.first)), least(row.last - 1, least(above.last, below.last))};
    if (is_empty(above) || is_empty(below) || is_empty(inner)) {
        stroke_run(c, y, row, pen);
        return;
    }
    stroke_run(c, y, (struct draw_range){row.first, inner.first - 1}, pen);
    stroke_run(c, y, (struct draw_range){inner.last + 1, row.last}, pen);
}

void draw_ellipse(struct canvas *c, struct draw_point a, struct draw_point b, const struct draw_pen *pen) {
    struct draw_range rows, edge_rows;
    in_order(&a, &b);
    rows = within((struct draw_range){a.y, b.y}, c->height, 0);
    edge_rows = within((struct draw_range){a.y, b.y}, c->height, tip_of(pen));
    for (int64_t y = rows.first; pen->filled && y <= rows.last; y++) {
        fill_span(c, y, ellipse_row(a, b, y), pen->color);
    }
    for (int64_t y = edge_rows.first; y <= edge_rows.last; y++) {
        ellipse_edge_row(c, a, b, y, pen);
    }
}

bool draw_pick(const struct canvas *c, struct draw_point at, canvas_color *color) {
    if (at.x < 0 || at.y < 0 || at.x >= c->width || at.y >= c->height) {
        return false;
    }
    *color = c->px[(size_t)at.y * (size_t)c->stride + (size_t)at.x];
    return true;
}

/* A flood on its way: the pixels coloured and still to be looked around, by their number in the picture (row x width + column). */
struct flood {
    struct canvas *c;
    uint32_t *queue;
    size_t taken; /* how many entered the queue: how many were coloured */
    canvas_color was, color;
};

/* The pixel coloured and queued when it is in the picture and still of the colour being replaced. */
static void flood_take(struct flood *f, int32_t x, int32_t y) {
    uint32_t *px;
    if (x < 0 || y < 0 || x >= f->c->width || y >= f->c->height) {
        return;
    }
    px = f->c->px + (size_t)y * (size_t)f->c->stride + (size_t)x;
    if (*px == f->was) {
        *px = f->color;
        f->queue[f->taken++] = (uint32_t)y * (uint32_t)f->c->width + (uint32_t)x;
    }
}

/* The queue worked through: each pixel in it takes its four neighbours. */
static void flood_spread(struct flood *f) {
    for (size_t next = 0; next < f->taken; next++) {
        int32_t x = (int32_t)(f->queue[next] % (uint32_t)f->c->width), y = (int32_t)(f->queue[next] / (uint32_t)f->c->width);
        flood_take(f, x - 1, y);
        flood_take(f, x + 1, y);
        flood_take(f, x, y - 1);
        flood_take(f, x, y + 1);
    }
}

int64_t draw_flood(struct canvas *c, struct draw_point at, canvas_color color) {
    struct flood f = {.c = c, .color = color};
    if (!draw_pick(c, at, &f.was) || f.was == color) {
        return 0;
    }
    f.queue = malloc((size_t)c->width * (size_t)c->height * sizeof *f.queue);
    if (f.queue == NULL) {
        return -1;
    }
    flood_take(&f, at.x, at.y);
    flood_spread(&f);
    free(f.queue);
    return (int64_t)f.taken;
}

struct canvas_rect draw_bounds(const struct canvas *c, struct draw_point a, struct draw_point b, int32_t size) {
    struct draw_pen pen = {.size = size};
    struct draw_range columns, rows;
    in_order(&a, &b);
    columns = within((struct draw_range){(int64_t)a.x - tip_of(&pen), (int64_t)b.x + tip_of(&pen)}, c->width, 0);
    rows = within((struct draw_range){(int64_t)a.y - tip_of(&pen), (int64_t)b.y + tip_of(&pen)}, c->height, 0);
    if (is_empty(columns) || is_empty(rows)) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){(int32_t)columns.first, (int32_t)rows.first, (int32_t)(columns.last - columns.first + 1),
                                (int32_t)(rows.last - rows.first + 1)};
}

struct canvas_rect draw_union(struct canvas_rect a, struct canvas_rect b) {
    int32_t x, y;
    if (a.w <= 0 || a.h <= 0) {
        return b;
    }
    if (b.w <= 0 || b.h <= 0) {
        return a;
    }
    x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y;
    return (struct canvas_rect){x, y, (int32_t)most(a.x + a.w, b.x + b.w) - x, (int32_t)most(a.y + a.h, b.y + b.h) - y};
}
