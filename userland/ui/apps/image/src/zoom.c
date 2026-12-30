/* zoom — see zoom.h. */
#include "zoom.h"

#include <stdlib.h>

#define CHECK 8 /* a check's side in window pixels */
#define CHECK_LIGHT 0xffffffffu
#define CHECK_DARK 0xffc8ccd2u
#define DASH 4

static const uint32_t steps[] = {125, 250, 333, 500, 667, 1000, 1500, 2000, 3000, 4000, 6000, 8000, 12000, 16000};
#define STEPS (sizeof steps / sizeof steps[0])

/* One row of the window being drawn: the picture's column under each window
 * column (-1: none; one more on each side than is drawn), and the picture's
 * rows under this window row and the ones above and below it. */
struct row {
    const struct zoom_scene *scene;
    const int32_t *column; /* column[i + 1] is window column first + i */
    int32_t first, count;
    int32_t above, at, below;
};

uint32_t zoom_step(uint32_t zoom, int direction) {
    uint32_t step = direction > 0 ? ZOOM_MOST : ZOOM_LEAST;
    for (size_t i = 0; i < STEPS; i++) {
        if (direction > 0 && steps[i] > zoom) {
            return steps[i];
        }
        if (direction <= 0 && steps[i] < zoom) {
            step = steps[i];
        }
    }
    return step;
}

uint32_t zoom_fitting(int32_t picture_w, int32_t picture_h, struct canvas_rect space) {
    uint32_t fitting = ZOOM_LEAST;
    for (size_t i = 0; i < STEPS && steps[i] <= ZOOM_ACTUAL; i++) {
        if ((int64_t)picture_w * steps[i] / 1000 <= space.w && (int64_t)picture_h * steps[i] / 1000 <= space.h) {
            fitting = steps[i];
        }
    }
    return fitting;
}

/* The pan one way that puts the same share of the drawn picture under a
 * window point after a zoom as before it: the picture was drawn `was` long
 * from `was_from`, and is `now` long in a space that begins at `space_from`. */
static int32_t pan_keeping(int32_t point, int32_t was_from, int32_t was, int32_t now, int32_t space_from) {
    double share = was > 0 ? ((double)point - was_from) / was : 0.5;
    double pan = share * now - ((double)point - space_from);
    return pan < 0 ? 0 : pan > INT32_MAX / 2 ? INT32_MAX / 2 : (int32_t)pan;
}

void zoom_set(struct view *v, struct canvas_rect space, uint32_t zoom, int32_t x, int32_t y) {
    struct canvas_rect before = view_drawn(v, space), now;
    v->zoom = zoom < ZOOM_LEAST ? ZOOM_LEAST : zoom > ZOOM_MOST ? ZOOM_MOST : zoom;
    now = view_drawn(v, space);
    v->pan_x = pan_keeping(x, before.x, before.w, now.w, space.x);
    v->pan_y = pan_keeping(y, before.y, before.h, now.h, space.y);
    view_clamp(v, space);
}

/* `value` times `of` over `per`, rounded down also below 0. */
static int64_t share_floor(int64_t value, int64_t of, int64_t per) {
    int64_t product = value * of;
    return product >= 0 ? product / per : -((-product + per - 1) / per);
}

bool zoom_to_picture(const struct view *v, struct canvas_rect space, int32_t x, int32_t y, struct draw_point *at) {
    struct canvas_rect drawn = view_drawn(v, space);
    if (drawn.w <= 0 || drawn.h <= 0) {
        return false;
    }
    at->x = (int32_t)share_floor((int64_t)x - drawn.x, v->picture_w, drawn.w);
    at->y = (int32_t)share_floor((int64_t)y - drawn.y, v->picture_h, drawn.h);
    return at->x >= 0 && at->y >= 0 && at->x < v->picture_w && at->y < v->picture_h;
}

/* The part two rectangles share; no size when none. */
static struct canvas_rect shared(struct canvas_rect a, struct canvas_rect b) {
    int32_t x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    int32_t x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w, y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0 || x1 <= x0 || y1 <= y0) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){x0, y0, x1 - x0, y1 - y0};
}

struct canvas_rect zoom_to_window(const struct view *v, struct canvas_rect space, struct canvas_rect part) {
    struct canvas_rect drawn = view_drawn(v, space), shown;
    if (drawn.w <= 0 || drawn.h <= 0 || part.w <= 0 || part.h <= 0) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    shown.x = drawn.x + (int32_t)share_floor(part.x, drawn.w, v->picture_w) - 1;
    shown.y = drawn.y + (int32_t)share_floor(part.y, drawn.h, v->picture_h) - 1;
    shown.w = drawn.x + (int32_t)share_floor((int64_t)part.x + part.w, drawn.w, v->picture_w) + 2 - shown.x;
    shown.h = drawn.y + (int32_t)share_floor((int64_t)part.y + part.h, drawn.h, v->picture_h) + 2 - shown.y;
    return shared(shown, space);
}

/* The picture's column or row under a window one: -1 outside the drawn picture. */
static int32_t under(int32_t point, int32_t drawn_from, int32_t drawn, int32_t picture) {
    if (point < drawn_from || point >= drawn_from + drawn) {
        return -1;
    }
    return (int32_t)(((int64_t)point - drawn_from) * picture / drawn);
}

static bool held(const struct row *r, int32_t column, int32_t row) {
    return column >= 0 && row >= 0 && select_holds(r->scene->selection, column, row);
}

/* Whether window column `i` of the row is on the selection's edge: selected, with a window pixel beside it that is not. */
static bool on_the_edge(const struct row *r, int32_t i) {
    int32_t here = r->column[i + 1];
    if (r->scene->selection == NULL || !r->scene->selection->any || !held(r, here, r->at)) {
        return false;
    }
    return !held(r, r->column[i], r->at) || !held(r, r->column[i + 2], r->at) || !held(r, here, r->above) ||
           !held(r, here, r->below);
}

/* A straight pixel as the window shows it at (x, y): over the checks where it is see-through. */
static canvas_color over_checks(uint32_t straight, int32_t x, int32_t y) {
    canvas_color check = (((x / CHECK) + (y / CHECK)) & 1) != 0 ? CHECK_DARK : CHECK_LIGHT;
    if ((straight >> 24) == 255u) {
        return straight;
    }
    return canvas_over(canvas_rgba((uint8_t)(straight >> 16), (uint8_t)(straight >> 8), (uint8_t)straight, (uint8_t)(straight >> 24)),
                       check);
}

/* One row of the window drawn from the picture's row under it. */
static void draw_row(struct canvas *out, const struct row *r, int32_t y) {
    uint32_t *to = out->px + (size_t)y * (size_t)out->stride;
    const uint32_t *from = r->scene->flat + (size_t)(r->at < 0 ? 0 : r->at) * (size_t)r->scene->view.picture_w;
    for (int32_t i = 0; i < r->count; i++) {
        int32_t x = r->first + i, column = r->column[i + 1];
        if (r->at < 0 || column < 0) {
            to[x] = r->scene->around;
        } else if (on_the_edge(r, i)) {
            to[x] = (((x + y) / DASH) & 1) != 0 ? 0xff000000u : 0xffffffffu;
        } else {
            to[x] = over_checks(from[column], x - r->scene->space.x, y - r->scene->space.y);
        }
    }
}

bool zoom_draw(struct canvas *out, const struct zoom_scene *scene, struct canvas_rect clip) {
    struct canvas_rect drawn = view_drawn(&scene->view, scene->space), part = canvas_clip(out, shared(clip, scene->space));
    int32_t *column = malloc(((size_t)(part.w > 0 ? part.w : 0) + 2u) * sizeof *column);
    struct row r = {.scene = scene, .column = column, .first = part.x, .count = part.w};
    if (column == NULL) {
        return false;
    }
    for (int32_t i = -1; i <= part.w; i++) {
        column[i + 1] = under(part.x + i, drawn.x, drawn.w, scene->view.picture_w);
    }
    for (int32_t y = part.y; y < part.y + part.h; y++) {
        r.above = under(y - 1, drawn.y, drawn.h, scene->view.picture_h);
        r.at = under(y, drawn.y, drawn.h, scene->view.picture_h);
        r.below = under(y + 1, drawn.y, drawn.h, scene->view.picture_h);
        draw_row(out, &r, y);
    }
    free(column);
    return true;
}
