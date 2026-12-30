#include "geom.h"

#include <stdlib.h>
#include <string.h>

static int64_t least(int64_t a, int64_t b) {
    return a < b ? a : b;
}

static int64_t most(int64_t a, int64_t b) {
    return a > b ? a : b;
}

/* A length that may be wider than an int32_t holds, as the widest one that is held. */
static int32_t held(int64_t length) {
    return (int32_t)least(length, INT32_MAX);
}

static bool has_area(struct canvas_rect r) {
    return r.w > 0 && r.h > 0;
}

struct canvas_rect geom_of_drag(struct geom_point from, struct geom_point to) {
    int64_t left = least(from.x, to.x), top = least(from.y, to.y);
    return (struct canvas_rect){(int32_t)left, (int32_t)top, held(most(from.x, to.x) - left), held(most(from.y, to.y) - top)};
}

bool geom_crop(struct canvas_rect r, int32_t width, int32_t height, struct canvas_rect *out) {
    int64_t left = most(r.x, 0), top = most(r.y, 0);
    int64_t right = least((int64_t)r.x + r.w, width), bottom = least((int64_t)r.y + r.h, height);
    if (r.w <= 0 || r.h <= 0 || right <= left || bottom <= top) {
        return false;
    }
    *out = (struct canvas_rect){(int32_t)left, (int32_t)top, (int32_t)(right - left), (int32_t)(bottom - top)};
    return true;
}

bool geom_cut(const struct canvas *from, struct canvas_rect r, struct canvas *out) {
    struct canvas_rect cut;
    uint32_t *px;
    if (from == NULL || from->px == NULL || !geom_crop(r, from->width, from->height, &cut)) {
        return false;
    }
    px = malloc((size_t)cut.w * (size_t)cut.h * 4u);
    if (px == NULL) {
        return false;
    }
    for (int32_t y = 0; y < cut.h; y++) {
        memcpy(px + (size_t)y * (size_t)cut.w, from->px + (size_t)(cut.y + y) * (size_t)from->stride + (size_t)cut.x,
               (size_t)cut.w * 4u);
    }
    *out = (struct canvas){px, cut.w, cut.h, cut.w};
    return true;
}

struct canvas_rect geom_union(struct canvas_rect a, struct canvas_rect b) {
    int64_t left = least(a.x, b.x), top = least(a.y, b.y);
    if (!has_area(a) || !has_area(b)) {
        return has_area(a) ? a : b;
    }
    return (struct canvas_rect){(int32_t)left, (int32_t)top, held(most((int64_t)a.x + a.w, (int64_t)b.x + b.w) - left),
                                held(most((int64_t)a.y + a.h, (int64_t)b.y + b.h) - top)};
}

struct canvas_rect geom_fit(struct canvas_rect room, int32_t width, int32_t height) {
    int64_t w = width, h = height;
    if (!has_area(room) || width <= 0 || height <= 0) {
        return (struct canvas_rect){room.x, room.y, 0, 0};
    }
    if (w > room.w) {
        h = most(h * room.w / w, 1), w = room.w;
    }
    if (h > room.h) {
        w = most((int64_t)width * room.h / height, 1), h = room.h;
    }
    return (struct canvas_rect){(int32_t)(room.x + (room.w - w) / 2), (int32_t)(room.y + (room.h - h) / 2), (int32_t)w, (int32_t)h};
}

bool geom_inside(struct canvas_rect r, int32_t x, int32_t y) {
    return has_area(r) && x >= r.x && y >= r.y && (int64_t)x - r.x < r.w && (int64_t)y - r.y < r.h;
}

/* A place along `shown` pixels of the window as one along `whole` pixels of the picture, kept inside it. */
static int32_t along(int64_t place, int64_t shown, int64_t whole) {
    return (int32_t)least(most(place * whole / shown, 0), whole - 1);
}

bool geom_to_picture(struct canvas_rect shown, int32_t width, int32_t height, int32_t x, int32_t y, struct geom_point *out) {
    if (!has_area(shown) || width <= 0 || height <= 0) {
        return false;
    }
    *out = (struct geom_point){along((int64_t)x - shown.x, shown.w, width), along((int64_t)y - shown.y, shown.h, height)};
    return true;
}
