/* tools — see tools.h. */
#include "tools.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "layers.h"

static size_t place(const struct tools_target *t, int32_t x, int32_t y) {
    return (size_t)y * (size_t)t->width + (size_t)x;
}

/* The brush's size as it is taken: 1 at the least, TOOLS_SIZE_MAX at the most. */
static int32_t size_taken(const struct tools_brush *brush) {
    return brush->size < 1 ? 1 : brush->size > TOOLS_SIZE_MAX ? TOOLS_SIZE_MAX : brush->size;
}

/* How much the tip covers a pixel `d` from its middle: all of it inside `core`, none from `edge` on. */
static uint32_t coverage(float d, float core, float edge) {
    if (d <= core) {
        return 255u;
    }
    return d >= edge ? 0u : (uint32_t)(255.0f * (edge - d) / (edge - core) + 0.5f);
}

void tools_dab(struct canvas *cover, struct draw_point at, const struct tools_brush *brush) {
    int32_t size = size_taken(brush), reach = size / 2 + 1;
    float radius = (float)size / 2.0f, core = radius * (float)(brush->hardness > TOOLS_HARD ? TOOLS_HARD : brush->hardness) / 100.0f;
    struct canvas_rect box;
    if (at.x < -reach || at.y < -reach || at.x > cover->width + reach || at.y > cover->height + reach) {
        return;
    }
    box = canvas_clip(cover, (struct canvas_rect){at.x - reach, at.y - reach, 2 * reach + 1, 2 * reach + 1});
    for (int32_t y = box.y; y < box.y + box.h; y++) {
        uint32_t *row = cover->px + (size_t)y * (size_t)cover->stride;
        for (int32_t x = box.x; x < box.x + box.w; x++) {
            uint32_t c = coverage(hypotf((float)(x - at.x), (float)(y - at.y)), core, radius + 0.5f);
            row[x] = c > row[x] ? c : row[x];
        }
    }
}

void tools_stroke(struct canvas *cover, struct draw_point a, struct draw_point b, const struct tools_brush *brush) {
    double dx = (double)b.x - a.x, dy = (double)b.y - a.y, longer = fabs(dx) > fabs(dy) ? fabs(dx) : fabs(dy);
    int32_t apart = size_taken(brush) / 8 < 1 ? 1 : size_taken(brush) / 8;
    double steps = ceil(longer / apart);
    int32_t dabs = steps > TOOLS_DABS_MAX ? TOOLS_DABS_MAX : (int32_t)steps;
    for (int32_t i = 0; i <= dabs; i++) {
        double part = steps > 0 ? i / steps : 0.0;
        tools_dab(cover, (struct draw_point){(int32_t)lround(a.x + dx * part), (int32_t)lround(a.y + dy * part)}, brush);
    }
}

/* `value` brought between 0 and `most`. */
static int64_t within(int64_t value, int32_t most) {
    return value < 0 ? 0 : value > most ? most : value;
}

struct canvas_rect tools_touched(int32_t width, int32_t height, struct draw_point a, struct draw_point b, int32_t size) {
    struct tools_brush tip = {.size = size};
    int64_t reach = size_taken(&tip) / 2 + 2;
    int64_t x0 = within((a.x < b.x ? a.x : b.x) - reach, width), x1 = within((a.x > b.x ? a.x : b.x) + reach + 1, width);
    int64_t y0 = within((a.y < b.y ? a.y : b.y) - reach, height), y1 = within((a.y > b.y ? a.y : b.y) + reach + 1, height);
    if (x1 <= x0 || y1 <= y0) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){(int32_t)x0, (int32_t)y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
}

/* How strong the ink is on a pixel covered `cover` of 255. */
static uint32_t strength(uint32_t cover, const struct tools_ink *ink) {
    uint32_t own = ink->erase ? 255u : ink->color >> 24;
    return layer_alpha_at(canvas_div255(cover * own), ink->opacity > LAYER_OPAQUE ? LAYER_OPAQUE : ink->opacity);
}

/* A pixel with the ink on it at a strength of 255: the colour over it, or its alpha taken away. */
static uint32_t inked(uint32_t before, uint32_t alpha, const struct tools_ink *ink) {
    uint32_t left;
    if (!ink->erase) {
        return layer_mix(before, ink->color, alpha, BLEND_NORMAL);
    }
    left = canvas_div255((before >> 24) * (255u - alpha));
    return left == 0 ? 0 : (before & 0xffffffu) | left << 24;
}

void tools_apply(const struct tools_target *t, const struct canvas *cover, struct canvas_rect r,
                 const struct tools_ink *ink) {
    r = canvas_clip(cover, doc_clip(t->width, t->height, r));
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        const uint32_t *covered = cover->px + (size_t)y * (size_t)cover->stride;
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            uint32_t alpha = select_covers(t->selection, x, y) ? strength(covered[x] & 0xffu, ink) : 0;
            t->px[place(t, x, y)] = alpha != 0 ? inked(t->before[place(t, x, y)], alpha, ink) : t->before[place(t, x, y)];
        }
    }
}

/* The ink at its full strength on every pixel that was reached and that the selection covers. */
static void ink_the_reached(const struct tools_target *t, const uint8_t *reached, const struct tools_ink *ink) {
    uint32_t alpha = strength(255u, ink);
    for (int32_t y = 0; y < t->height; y++) {
        for (int32_t x = 0; x < t->width; x++) {
            if (reached[place(t, x, y)] != 0 && select_covers(t->selection, x, y)) {
                t->px[place(t, x, y)] = inked(t->before[place(t, x, y)], alpha, ink);
            }
        }
    }
}

int64_t tools_bucket(const struct tools_target *t, struct draw_point at, uint32_t tolerance,
                     const struct tools_ink *ink) {
    uint8_t *reached;
    int64_t count;
    if (!select_covers(t->selection, at.x, at.y)) {
        return 0;
    }
    reached = calloc((size_t)t->width * (size_t)t->height, 1);
    count = reached != NULL ? select_flood(t->before, t->width, t->height, at, tolerance, reached) : -1;
    if (count > 0) {
        ink_the_reached(t, reached, ink);
    }
    free(reached);
    return count;
}

uint32_t tools_between(uint32_t from, uint32_t to, uint32_t part) {
    uint32_t out = 0;
    part = part > 256u ? 256u : part;
    for (unsigned shift = 0; shift < 32u; shift += 8u) {
        uint32_t a = (from >> shift) & 0xffu, b = (to >> shift) & 0xffu;
        out |= ((a * (256u - part) + b * part + 128u) >> 8) << shift;
    }
    return out;
}

/* How far along the way from a to b the point (x, y) lies, in 256ths, kept between the ends. */
static uint32_t part_along(struct draw_point a, struct draw_point b, int32_t x, int32_t y) {
    double dx = (double)b.x - a.x, dy = (double)b.y - a.y, length = dx * dx + dy * dy;
    double along = length > 0 ? (((double)x - a.x) * dx + ((double)y - a.y) * dy) / length : 0.0;
    return along <= 0 ? 0 : along >= 1 ? 256u : (uint32_t)(along * 256.0 + 0.5);
}

void tools_gradient(const struct tools_target *t, struct draw_point a, struct draw_point b, uint32_t to,
                    const struct tools_ink *ink) {
    struct canvas_rect r = doc_clip(t->width, t->height, select_area(t->selection));
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            uint32_t colour = tools_between(ink->color, to, part_along(a, b, x, y));
            uint32_t alpha = layer_alpha_at(colour >> 24, ink->opacity > LAYER_OPAQUE ? LAYER_OPAQUE : ink->opacity);
            if (select_covers(t->selection, x, y)) {
                t->px[place(t, x, y)] = layer_mix(t->before[place(t, x, y)], colour, alpha, BLEND_NORMAL);
            }
        }
    }
}

void tools_clear(const struct tools_target *t) {
    for (int32_t y = 0; y < t->height; y++) {
        for (int32_t x = 0; x < t->width; x++) {
            t->px[place(t, x, y)] = select_covers(t->selection, x, y) ? 0 : t->before[place(t, x, y)];
        }
    }
}

/* The pixel that was at (x, y) put over what is (dx, dy) further on, when that is in the layer. */
static void land(const struct tools_target *t, int32_t x, int32_t y, int32_t dx, int32_t dy) {
    int64_t to_x = (int64_t)x + dx, to_y = (int64_t)y + dy;
    uint32_t moved = t->before[place(t, x, y)];
    if (to_x >= 0 && to_y >= 0 && to_x < t->width && to_y < t->height && (moved >> 24) != 0) {
        uint32_t *under = &t->px[place(t, (int32_t)to_x, (int32_t)to_y)];
        *under = layer_mix(*under, moved, moved >> 24, BLEND_NORMAL);
    }
}

void tools_move(const struct tools_target *t, int32_t dx, int32_t dy) {
    tools_clear(t);
    for (int32_t y = 0; y < t->height; y++) {
        for (int32_t x = 0; x < t->width; x++) {
            if (select_covers(t->selection, x, y)) {
                land(t, x, y, dx, dy);
            }
        }
    }
}

uint32_t *tools_lifted(const struct tools_target *t, struct canvas_rect *area) {
    uint32_t *lifted;
    *area = doc_clip(t->width, t->height, select_area(t->selection));
    lifted = calloc((size_t)area->w * (size_t)area->h + 1u, sizeof *lifted);
    for (int32_t y = 0; lifted != NULL && y < area->h; y++) {
        for (int32_t x = 0; x < area->w; x++) {
            if (select_covers(t->selection, area->x + x, area->y + y)) {
                lifted[(size_t)y * (size_t)area->w + (size_t)x] = t->px[place(t, area->x + x, area->y + y)];
            }
        }
    }
    return lifted;
}

void tools_put(uint32_t *px, int32_t width, int32_t height, const uint32_t *lifted, struct canvas_rect area) {
    struct canvas_rect in = doc_clip(width, height, area);
    for (int32_t y = in.y; y < in.y + in.h; y++) {
        const uint32_t *from = lifted + (size_t)(y - area.y) * (size_t)area.w + (size_t)(in.x - area.x);
        memcpy(px + (size_t)y * (size_t)width + (size_t)in.x, from, (size_t)in.w * sizeof *px);
    }
}
