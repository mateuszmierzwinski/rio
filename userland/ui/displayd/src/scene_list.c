#include "scene_list.h"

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
static void glass_of(const struct scene *s, struct accel_list *l, uint32_t picture, const struct window *w) {
    struct canvas_rect band = scene_opaque_band(s, w);
    struct accel_rect whole = as_accel(w->at);
    if (picture == 0u || w->glass.px == NULL) {
        return;
    }
    if (band.w <= 0 || band.h <= 0) {
        accel_layer(l, whole, picture, ALL, 255);
        return;
    }
    accel_part(l, whole, ALL, picture, (struct accel_rect){whole.x, whole.y, whole.w, (float)(band.y - w->at.y)}, false);
    accel_part(l, whole, ALL, picture, as_accel(band), true);
    accel_part(l, whole, ALL, picture,
               (struct accel_rect){whole.x, (float)(band.y + band.h), whole.w, (float)(w->at.y + w->at.h - band.y - band.h)},
               false);
}

static void window_of(const struct scene *s, const struct scene_pictures *p, uint32_t slot, struct accel_list *l) {
    const struct window *w = &s->window[slot];
    struct canvas_rect around = scene_footprint(w);
    layer_at(l, p->window[slot].shadow, &w->shadow, around.x, around.y);
    glass_of(s, l, p->window[slot].glass, w);
    surface_of(l, p->window[slot].surface, w, s->radius);
    layer_at(l, p->window[slot].frame, &w->frame, w->at.x, w->at.y);
}

void scene_list(const struct scene *s, const struct scene_pictures *p, struct canvas_rect inside,
                struct accel_list *l) {
    struct accel_rect screen = {0, 0, (float)s->back.width, (float)s->back.height};
    accel_list_reset(l);
    accel_clip(l, inside.x, inside.y, inside.w, inside.h);
    if (p->wallpaper != 0u) {
        accel_part(l, screen, ALL, p->wallpaper, screen, true);
    }
    if (s->panel != NULL && s->panel_under) {
        layer_at(l, p->panel, s->panel, s->panel_at.x, s->panel_at.y);
    }
    for (uint32_t i = 0; i < s->windows; i++) {
        if (!s->window[s->order[i]].hidden) {
            window_of(s, p, s->order[i], l);
        }
    }
    if (s->panel != NULL && !s->panel_under) {
        layer_at(l, p->panel, s->panel, s->panel_at.x, s->panel_at.y);
    }
}
