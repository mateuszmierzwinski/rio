#include "rects.h"

static int32_t lo(int32_t a, int32_t b) {
    return a < b ? a : b;
}

static int32_t hi(int32_t a, int32_t b) {
    return a > b ? a : b;
}

bool rect_empty(struct canvas_rect r) {
    return r.w <= 0 || r.h <= 0;
}

struct canvas_rect rect_intersect(struct canvas_rect a, struct canvas_rect b) {
    int32_t x0 = hi(a.x, b.x), y0 = hi(a.y, b.y);
    int64_t x1 = lo(a.x + a.w, b.x + b.w), y1 = lo(a.y + a.h, b.y + b.h);
    if (rect_empty(a) || rect_empty(b) || x1 <= x0 || y1 <= y0) {
        return (struct canvas_rect){x0, y0, 0, 0};
    }
    return (struct canvas_rect){x0, y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
}

bool rect_overlaps(struct canvas_rect a, struct canvas_rect b) {
    return !rect_empty(rect_intersect(a, b));
}

struct canvas_rect rect_union(struct canvas_rect a, struct canvas_rect b) {
    int32_t x0, y0;
    if (rect_empty(a) || rect_empty(b)) {
        return rect_empty(a) ? b : a;
    }
    x0 = lo(a.x, b.x), y0 = lo(a.y, b.y);
    return (struct canvas_rect){x0, y0, hi(a.x + a.w, b.x + b.w) - x0, hi(a.y + a.h, b.y + b.h) - y0};
}

struct canvas_rect rect_grow(struct canvas_rect r, int32_t n) {
    return (struct canvas_rect){r.x - n, r.y - n, r.w + 2 * n, r.h + 2 * n};
}

uint32_t rect_subtract(struct canvas_rect a, struct canvas_rect b, struct canvas_rect out[4]) {
    struct canvas_rect cut = rect_intersect(a, b);
    uint32_t n = 0;
    if (rect_empty(cut)) {
        out[0] = a;
        return rect_empty(a) ? 0u : 1u;
    }
    struct canvas_rect piece[4] = {
        {a.x, a.y, a.w, cut.y - a.y},
        {a.x, cut.y + cut.h, a.w, a.y + a.h - (cut.y + cut.h)},
        {a.x, cut.y, cut.x - a.x, cut.h},
        {cut.x + cut.w, cut.y, a.x + a.w - (cut.x + cut.w), cut.h},
    };
    for (uint32_t i = 0; i < 4; i++) {
        if (!rect_empty(piece[i])) {
            out[n++] = piece[i];
        }
    }
    return n;
}

/* v moved to lie in [low, high - size]: the nearer end when it is outside. */
static int32_t slid(int32_t v, int32_t size, int32_t low, int32_t high) {
    return v < low ? low : (v + size > high ? high - size : v);
}

bool rect_moved_inside(struct canvas_rect r, struct canvas_rect area, struct canvas_rect *moved) {
    if (r.w > area.w || r.h > area.h) {
        return false;
    }
    *moved = (struct canvas_rect){slid(r.x, r.w, area.x, area.x + area.w), slid(r.y, r.h, area.y, area.y + area.h), r.w, r.h};
    return true;
}

#define CASCADE_PLACES 8u

/* `at`, moved back so that at + length ends inside [low, low + room), but not before `low`. */
static int32_t kept_inside(int32_t at, int32_t length, int32_t low, int32_t room) {
    if (at + length > low + room) {
        at = low + room - length;
    }
    return at < low ? low : at;
}

struct canvas_rect rect_cascade(struct canvas_rect first, uint32_t nth, int32_t step, struct canvas_rect screen) {
    int32_t along = (int32_t)(nth % CASCADE_PLACES) * step;
    return (struct canvas_rect){kept_inside(first.x + along, first.w, screen.x, screen.w),
                                kept_inside(first.y + along, first.h, screen.y, screen.h), first.w, first.h};
}
