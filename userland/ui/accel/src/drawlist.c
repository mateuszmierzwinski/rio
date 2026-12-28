#include "drawlist.h"

void accel_list_init(struct accel_list *l, struct accel_quad *quads, uint32_t room, struct accel_batch *batches,
                     uint32_t roomb, int32_t width, int32_t height) {
    l->quads = quads, l->room = room;
    l->batches = batches, l->roomb = roomb;
    l->width = width, l->height = height;
    accel_list_reset(l);
}

void accel_list_reset(struct accel_list *l) {
    l->n = l->nb = l->dropped = 0;
    accel_clip_none(l);
}

static int32_t at_least(int32_t v, int32_t low) {
    return v < low ? low : v;
}

void accel_clip(struct accel_list *l, int32_t x, int32_t y, int32_t w, int32_t h) {
    int32_t x1 = x + w < l->width ? x + w : l->width, y1 = y + h < l->height ? y + h : l->height;
    l->clip_x = at_least(x, 0), l->clip_y = at_least(y, 0);
    l->clip_w = at_least(x1 - l->clip_x, 0), l->clip_h = at_least(y1 - l->clip_y, 0);
}

void accel_clip_none(struct accel_list *l) {
    l->clip_x = l->clip_y = 0, l->clip_w = l->width, l->clip_h = l->height;
}

static bool continues(const struct accel_list *l, const struct accel_batch *b, uint32_t texture, uint32_t mask) {
    return b->texture == texture && b->mask == mask && b->clip_x == l->clip_x && b->clip_y == l->clip_y && b->clip_w == l->clip_w &&
           b->clip_h == l->clip_h;
}

/* The batch the next quad joins: the last one when texture and clip are
 * its, a new one otherwise. NULL without room. */
static struct accel_batch *batch_for(struct accel_list *l, uint32_t texture, uint32_t mask) {
    struct accel_batch *b = l->nb != 0 ? &l->batches[l->nb - 1u] : 0;
    if (b != 0 && continues(l, b, texture, mask)) {
        return b;
    }
    if (l->nb == l->roomb) {
        return 0;
    }
    b = &l->batches[l->nb++];
    *b = (struct accel_batch){l->n, 0, texture, mask, l->clip_x, l->clip_y, l->clip_w, l->clip_h};
    return b;
}

static void unpack(uint32_t color, float out[4]) {
    out[0] = (float)((color >> 16) & 0xffu) / 255.0f;
    out[1] = (float)((color >> 8) & 0xffu) / 255.0f;
    out[2] = (float)(color & 0xffu) / 255.0f;
    out[3] = (float)(color >> 24) / 255.0f;
}

/* What every item is: a rectangle, where in the texture, two colours and a shape. */
struct item {
    struct accel_rect r, uv;
    uint32_t top, bottom, texture, mask;
    float radius, soft, reach;
    enum accel_kind kind;
};

/* Nothing is added for an empty clip or an empty shape: it would draw nothing. */
static void add(struct accel_list *l, const struct item *it) {
    struct accel_batch *b;
    struct accel_quad *q;
    if (l->clip_w == 0 || l->clip_h == 0 || it->r.w <= 0.0f || it->r.h <= 0.0f) {
        return;
    }
    b = l->n < l->room ? batch_for(l, it->texture, it->mask) : 0;
    if (b == 0) {
        l->dropped++;
        return;
    }
    q = &l->quads[l->n++];
    b->count++;
    *q = (struct accel_quad){.rect = {it->r.x, it->r.y, it->r.w, it->r.h},
                             .uv = {it->uv.x, it->uv.y, it->uv.x + it->uv.w, it->uv.y + it->uv.h},
                             .shape = {it->radius, it->soft, (float)it->kind, it->reach}};
    unpack(it->top, q->color);
    unpack(it->bottom, q->color2);
}

void accel_fill(struct accel_list *l, struct accel_rect r, uint32_t color) {
    add(l, &(struct item){.r = r, .top = color, .bottom = color, .kind = ACCEL_SOLID});
}

void accel_gradient(struct accel_list *l, struct accel_rect r, uint32_t top, uint32_t bottom) {
    add(l, &(struct item){.r = r, .top = top, .bottom = bottom, .kind = ACCEL_SOLID});
}

void accel_round(struct accel_list *l, struct accel_rect r, float radius, uint32_t color) {
    add(l, &(struct item){.r = r, .top = color, .bottom = color, .radius = radius, .soft = 1.0f, .reach = 1.0f,
                          .kind = ACCEL_SOLID});
}

void accel_shadow(struct accel_list *l, struct accel_rect r, float radius, float blur, uint32_t color) {
    add(l, &(struct item){.r = r, .top = color, .bottom = color, .radius = radius, .soft = blur, .reach = blur,
                          .kind = ACCEL_SOLID});
}

void accel_picture(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, float radius,
                   uint32_t tint) {
    add(l, &(struct item){.r = r, .uv = uv, .top = tint, .bottom = tint, .texture = texture, .radius = radius,
                          .soft = radius > 0.0f ? 1.0f : 0.0f, .kind = ACCEL_PICTURE});
}

void accel_layer(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, uint32_t alpha) {
    uint32_t tint = (alpha > 255u ? 255u : alpha) << 24 | 0xffffffu;
    add(l, &(struct item){.r = r, .uv = uv, .top = tint, .bottom = tint, .texture = texture, .kind = ACCEL_LAYER});
}

void accel_layer_round(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv, float radius) {
    add(l, &(struct item){.r = r, .uv = uv, .top = 0xffffffffu, .bottom = 0xffffffffu, .texture = texture,
                          .radius = radius, .soft = 1.0f, .kind = ACCEL_LAYER});
}

void accel_glass(struct accel_list *l, struct accel_rect whole, struct accel_rect part, uint32_t patch,
                 uint32_t mask, uint32_t veil, bool solid) {
    struct accel_rect its = {(part.x - whole.x) / whole.w, (part.y - whole.y) / whole.h, part.w / whole.w,
                             part.h / whole.h};
    add(l, &(struct item){.r = part, .uv = its, .top = veil, .bottom = veil, .texture = patch,
                          .mask = solid ? 0u : mask, .kind = solid ? ACCEL_GLASS_SOLID : ACCEL_GLASS});
}

void accel_glyph(struct accel_list *l, struct accel_rect r, uint32_t atlas, struct accel_rect uv, uint32_t color) {
    add(l, &(struct item){.r = r, .uv = uv, .top = color, .bottom = color, .texture = atlas, .kind = ACCEL_GLYPH});
}

enum accel_paints accel_quad_paints(const struct accel_quad *q) {
    static const enum accel_paints of_kind[] = {
        [ACCEL_SOLID] = ACCEL_PAINTS_SHAPES,         [ACCEL_PICTURE] = ACCEL_PAINTS_SHAPES,
        [ACCEL_GLYPH] = ACCEL_PAINTS_SHAPES,         [ACCEL_PICTURE_SOLID] = ACCEL_PAINTS_SOLID_PICTURE,
        [ACCEL_LAYER] = ACCEL_PAINTS_LAYER,          [ACCEL_GLASS] = ACCEL_PAINTS_GLASS,
        [ACCEL_GLASS_SOLID] = ACCEL_PAINTS_SOLID_GLASS};
    uint32_t kind = (uint32_t)(q->shape[2] + 0.5f);
    bool square_and_opaque = q->shape[0] == 0.0f && q->shape[1] == 0.0f && q->color[3] >= 1.0f && q->color2[3] >= 1.0f;
    if (kind > ACCEL_GLASS_SOLID) {
        return ACCEL_PAINTS_SHAPES;
    }
    if (kind == ACCEL_SOLID) {
        return square_and_opaque ? ACCEL_PAINTS_SOLID : ACCEL_PAINTS_SHAPES;
    }
    if (kind == ACCEL_LAYER && q->shape[1] != 0.0f) {
        return ACCEL_PAINTS_SHAPES; /* a layer with a round edge: the long shader works the edge out */
    }
    if (kind == ACCEL_PICTURE_SOLID && !square_and_opaque) {
        return ACCEL_PAINTS_SHAPES; /* a tinted or shaped one is a picture like any other */
    }
    return of_kind[kind];
}

bool accel_quad_solid(const struct accel_quad *q) {
    return accel_quad_paints(q) >= ACCEL_PAINTS_SOLID;
}

void accel_part(struct accel_list *l, struct accel_rect r, struct accel_rect uv, uint32_t texture,
                struct accel_rect part, bool solid) {
    struct accel_rect its = {uv.x + (part.x - r.x) / r.w * uv.w, uv.y + (part.y - r.y) / r.h * uv.h,
                             part.w / r.w * uv.w, part.h / r.h * uv.h};
    add(l, &(struct item){.r = part, .uv = its, .top = 0xffffffffu, .bottom = 0xffffffffu, .texture = texture,
                          .kind = solid ? ACCEL_PICTURE_SOLID : ACCEL_LAYER});
}

static void solid_part(struct accel_list *l, struct accel_rect r, struct accel_rect uv, uint32_t texture,
                       struct accel_rect part) {
    accel_part(l, r, uv, texture, part, true);
}

void accel_picture_opaque(struct accel_list *l, struct accel_rect r, uint32_t texture, struct accel_rect uv,
                          float radius) {
    float in = (float)(int32_t)(radius + 0.999f); /* whole pixels: the solid parts end on pixel edges */
    if (radius <= 0.0f) {
        solid_part(l, r, uv, texture, r);
        return;
    }
    accel_picture(l, r, texture, uv, radius, 0xffffffffu); /* the round whole, under its own middle */
    if (r.w <= 2.0f * in || r.h <= 2.0f * in) {
        return;
    }
    solid_part(l, r, uv, texture, (struct accel_rect){r.x + in, r.y, r.w - 2.0f * in, r.h});
    solid_part(l, r, uv, texture, (struct accel_rect){r.x, r.y + in, in, r.h - 2.0f * in});
    solid_part(l, r, uv, texture, (struct accel_rect){r.x + r.w - in, r.y + in, in, r.h - 2.0f * in});
}

uint32_t accel_run_end(const struct accel_list *l, const struct accel_batch *b, uint32_t from) {
    uint32_t end = b->first + b->count, at = from;
    enum accel_paints paints = accel_quad_paints(&l->quads[from]);
    while (at < end && accel_quad_paints(&l->quads[at]) == paints) {
        at++;
    }
    return at;
}
