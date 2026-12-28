#include "scene_list.h"

#include "rects.h"

#include <stddef.h>

static struct accel_rect as_accel(struct canvas_rect r) {
    return (struct accel_rect){(float)r.x, (float)r.y, (float)r.w, (float)r.h};
}

static const struct accel_rect ALL = {0, 0, 1, 1};

/* A canvas-sized picture laid at (x, y), all of it, blended. */
static void layer_at(struct accel_list *l, uint32_t picture, const struct canvas *c, int32_t x, int32_t y) {
    if (picture != 0u && c->px != NULL) {
        accel_layer(l, (struct accel_rect){(float)x, (float)y, (float)c->width, (float)c->height}, picture, ALL, 255);
    }
}

/* One round corner of a program's body from its picture: the square of twice the corner's side whose own
 * round corner is this one (at round_x, round_y), drawn as a rounded layer and cut to the corner. The
 * three rectangles of the body leave the corners out, and until 2026-12-28 nothing drew them on the GPU:
 * a corner showed the window's glass. */
static void corner_of(struct accel_list *l, uint32_t picture, const struct window *w, struct canvas_rect square,
                      int32_t round_x, int32_t round_y) {
    const int32_t was[4] = {l->clip_x, l->clip_y, l->clip_w, l->clip_h};
    struct canvas_rect in = rect_intersect(square, (struct canvas_rect){was[0], was[1], was[2], was[3]});
    float side = (float)(2 * square.w), width = (float)w->surface.width, height = (float)w->surface.height;
    struct accel_rect uv = {(float)(round_x - w->at.x) / width, (float)(round_y - w->at.y) / height, side / width,
                            side / height};
    if (rect_empty(in)) {
        return;
    }
    accel_clip(l, in.x, in.y, in.w, in.h);
    accel_layer_round(l, (struct accel_rect){(float)round_x, (float)round_y, side, side}, picture, uv, (float)square.w);
    accel_clip(l, was[0], was[1], was[2], was[3]);
}

/* What a program drew, in the body under its tab: the three rectangles
 * scene_compose draws (all but the corners), each with its part of the
 * picture, which may be larger than the window. */
static void body_of(struct accel_list *l, uint32_t picture, const struct window *w, int32_t r) {
    int32_t top = w->at.y + w->tab.height, foot = w->at.y + w->at.h - r;
    const struct canvas_rect parts[3] = {{w->at.x, top, w->at.w - r, r},
                                         {w->at.x, top + r, w->at.w, foot - top - r},
                                         {w->at.x + r, foot, w->at.w - 2 * r, r}};
    struct accel_rect whole = {(float)w->at.x, (float)w->at.y, (float)w->surface.width, (float)w->surface.height};
    for (uint32_t i = 0; i < 3u; i++) {
        accel_part(l, whole, ALL, picture, as_accel(parts[i]), w->opaque);
    }
    corner_of(l, picture, w, (struct canvas_rect){w->at.x + w->at.w - r, top, r, r}, w->at.x + w->at.w - 2 * r, top);
    corner_of(l, picture, w, (struct canvas_rect){w->at.x, foot, r, r}, w->at.x, foot - r);
    corner_of(l, picture, w, (struct canvas_rect){w->at.x + w->at.w - r, foot, r, r}, w->at.x + w->at.w - 2 * r, foot - r);
}

/* The list's clip cut to `part`, the list a program said drawn inside it, and the clip put back. */
static void said_in(struct accel_list *l, const struct window *w, struct accel_from *how, struct canvas_rect part) {
    const int32_t was[4] = {l->clip_x, l->clip_y, l->clip_w, l->clip_h};
    struct canvas_rect in = rect_intersect(part, (struct canvas_rect){was[0], was[1], was[2], was[3]});
    how->x = (float)w->at.x, how->y = (float)w->at.y;
    how->pixels_w = w->surface.width, how->pixels_h = w->surface.height;
    accel_clip(l, in.x, in.y, in.w, in.h);
    accel_from_list(l, w->said, how);
    accel_clip(l, was[0], was[1], was[2], was[3]);
}

/* Whether a fill item covers all of `square` (a rectangle of the screen) of the window at (x, y). */
static bool fills_all_of(const struct canvas_item *item, struct canvas_rect square, int32_t x, int32_t y) {
    struct canvas_rect r = {item->rect.x + x, item->rect.y + y, item->rect.w, item->rect.h};
    if (item->kind != CANVAS_ITEM_FILL && item->kind != CANVAS_ITEM_FILL_OVER) {
        return false;
    }
    if (item->clip.w > 0 && item->clip.h > 0) {
        r = rect_intersect(r, (struct canvas_rect){item->clip.x + x, item->clip.y + y, item->clip.w, item->clip.h});
    }
    return r.x <= square.x && r.y <= square.y && r.x + r.w >= square.x + square.w && r.y + r.h >= square.y + square.h;
}

/* One round corner of a said window's body: `square` is the corner's square, (round_x, round_y) where a
 * square of twice its side lies whose own round corner is this one. The list has no means to be cut
 * round, so the corner is drawn from the fills that cover all of it (a window's paper, a side list's
 * tint), each as that rounded square cut to the corner; words and small shapes in a corner are left out. */
static void said_corner(struct accel_list *l, const struct window *w, struct canvas_rect square, int32_t round_x,
                        int32_t round_y) {
    const int32_t was[4] = {l->clip_x, l->clip_y, l->clip_w, l->clip_h};
    struct canvas_rect in = rect_intersect(square, (struct canvas_rect){was[0], was[1], was[2], was[3]});
    struct accel_rect round = {(float)round_x, (float)round_y, (float)(2 * square.w), (float)(2 * square.h)};
    if (rect_empty(in)) {
        return;
    }
    accel_clip(l, in.x, in.y, in.w, in.h);
    for (uint32_t i = 0; i < w->said->count; i++) {
        if (fills_all_of(&w->said->items[i], square, w->at.x, w->at.y)) {
            accel_round(l, round, (float)square.w, accel_straight(w->said->items[i].color));
        }
    }
    accel_clip(l, was[0], was[1], was[2], was[3]);
}

/* What a program said it draws, where its pixels would be: in the body under its tab (the same three
 * rectangles and, as far as fills go, the three round corners between them), or over the whole window. */
static void said_of(struct accel_list *l, const struct window *w, struct accel_from *how, int32_t r) {
    int32_t top = w->at.y + w->tab.height, foot = w->at.y + w->at.h - r;
    const struct canvas_rect parts[3] = {{w->at.x, top, w->at.w - r, r},
                                         {w->at.x, top + r, w->at.w, foot - top - r},
                                         {w->at.x + r, foot, w->at.w - 2 * r, r}};
    if (!scene_shaped_by_server(w, r)) {
        said_in(l, w, how, w->at);
        return;
    }
    for (uint32_t i = 0; i < 3u; i++) {
        said_in(l, w, how, parts[i]);
    }
    said_corner(l, w, (struct canvas_rect){w->at.x + w->at.w - r, top, r, r}, w->at.x + w->at.w - 2 * r, top);
    said_corner(l, w, (struct canvas_rect){w->at.x, foot, r, r}, w->at.x, foot - r);
    said_corner(l, w, (struct canvas_rect){w->at.x + w->at.w - r, foot, r, r}, w->at.x + w->at.w - 2 * r, foot - r);
}

/* A window's own pixels: shaped into its body, or as they are. */
static void surface_of(struct accel_list *l, uint32_t picture, const struct window *w, int32_t r) {
    struct accel_rect whole = {(float)w->at.x, (float)w->at.y, (float)w->surface.width, (float)w->surface.height};
    if (picture == 0u || w->surface.px == NULL) {
        return;
    }
    if (scene_shaped_by_server(w, r)) {
        body_of(l, picture, w, r);
    } else {
        accel_part(l, whole, ALL, picture, whole, w->opaque);
    }
}

/* A window's glass: all of it a layer, or, where the scene knows its middle
 * band opaque, that band solid (it hides the window's own shadow and all
 * below it) between a layer above and a layer below. */
/* The three parts of a window's glass: above its opaque band, the band, and below it. Without a band, all is the first. */
struct glass_parts {
    struct accel_rect above, band, below;
    bool has_band;
};

static struct glass_parts parts_of(const struct scene *s, const struct window *w) {
    struct canvas_rect band = scene_opaque_band(s, w);
    struct accel_rect whole = as_accel(w->at);
    struct glass_parts p = {.above = whole, .has_band = band.w > 0 && band.h > 0};
    if (p.has_band) {
        p.above.h = (float)(band.y - w->at.y);
        p.band = as_accel(band);
        p.below = (struct accel_rect){whole.x, (float)(band.y + band.h), whole.w,
                                      (float)(w->at.y + w->at.h - band.y - band.h)};
    }
    return p;
}

/* A window's glass kept whole (scene_compose's): a layer, its opaque band solid. */
static void whole_glass(struct accel_list *l, uint32_t picture, const struct window *w, const struct glass_parts *p) {
    struct accel_rect whole = as_accel(w->at);
    accel_part(l, whole, ALL, picture, p->above, false);
    if (p->has_band) {
        accel_part(l, whole, ALL, picture, p->band, true);
        accel_part(l, whole, ALL, picture, p->below, false);
    }
}

/* A window's glass made by the renderer from its patch and its shape, a veil over it under a tab. */
static void made_glass(const struct scene *s, struct accel_list *l, const struct window *w, uint32_t patch,
                       uint32_t shape, const struct glass_parts *p) {
    struct accel_rect whole = as_accel(w->at);
    uint32_t veil = w->tab.height > 0 ? s->veil : 0u;
    accel_glass(l, whole, p->above, patch, shape, veil, false);
    if (p->has_band) {
        accel_glass(l, whole, p->band, patch, shape, veil, true);
        accel_glass(l, whole, p->below, patch, shape, veil, false);
    }
}

/* A window's glass: all of it blended, or, where the scene knows its middle
 * band opaque, that band solid (it hides the window's own shadow and all
 * below it) between a part above and a part below. */
static void glass_of(const struct scene *s, struct accel_list *l, const struct scene_pictures *pic, uint32_t slot) {
    const struct window *w = &s->window[slot];
    struct glass_parts p = parts_of(s, w);
    if (s->patches_only && pic->window[slot].patch != 0u && pic->window[slot].shape != 0u) {
        made_glass(s, l, w, pic->window[slot].patch, pic->window[slot].shape, &p);
    } else if (!s->patches_only && pic->window[slot].glass != 0u && w->glass.px != NULL) {
        whole_glass(l, pic->window[slot].glass, w, &p);
    }
}

static void window_of(const struct scene *s, const struct scene_pictures *p, uint32_t slot, struct accel_list *l) {
    const struct window *w = &s->window[slot];
    struct canvas_rect around = scene_footprint(w);
    layer_at(l, p->window[slot].shadow, &w->shadow, around.x, around.y);
    glass_of(s, l, p, slot);
    if (w->said != NULL && p->said != NULL && (!w->said_pixels || p->window[slot].surface != 0u)) {
        p->said->pixels = p->window[slot].surface;
        said_of(l, w, p->said, s->radius);
    } else {
        surface_of(l, p->window[slot].surface, w, s->radius);
    }
    layer_at(l, p->window[slot].frame, &w->frame, w->at.x, w->at.y);
}

/* The panel: its pixels, or, said, its glass and its list over it, cut to the panel. */
static void panel_of(const struct scene *s, const struct scene_pictures *p, struct accel_list *l) {
    const int32_t was[4] = {l->clip_x, l->clip_y, l->clip_w, l->clip_h};
    struct canvas_rect in = rect_intersect(s->panel_at, (struct canvas_rect){was[0], was[1], was[2], was[3]});
    if (s->panel_said == NULL || s->panel_glass == NULL || p->said == NULL || p->panel_glass == 0u) {
        layer_at(l, p->panel, s->panel, s->panel_at.x, s->panel_at.y);
        return;
    }
    layer_at(l, p->panel_glass, s->panel_glass, s->panel_at.x, s->panel_at.y);
    if (rect_empty(in)) {
        return;
    }
    p->said->x = (float)s->panel_at.x, p->said->y = (float)s->panel_at.y, p->said->pixels = 0u;
    accel_clip(l, in.x, in.y, in.w, in.h);
    accel_from_list(l, s->panel_said, p->said);
    accel_clip(l, was[0], was[1], was[2], was[3]);
}

void scene_list(const struct scene *s, const struct scene_pictures *p, struct canvas_rect inside,
                struct accel_list *l) {
    struct accel_rect screen = {0, 0, (float)s->back.width, (float)s->back.height};
    accel_clip(l, inside.x, inside.y, inside.w, inside.h);
    if (p->wallpaper != 0u) {
        accel_part(l, screen, ALL, p->wallpaper, screen, true);
    }
    if (s->panel != NULL && s->panel_under) {
        panel_of(s, p, l);
    }
    for (uint32_t i = 0; i < s->windows; i++) {
        if (!s->window[s->order[i]].hidden) {
            window_of(s, p, s->order[i], l);
        }
    }
    if (s->panel != NULL && !s->panel_under) {
        panel_of(s, p, l);
    }
}
