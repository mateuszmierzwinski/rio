#include "scene.h"

#include <stdlib.h>
#include <string.h>

#include "rects.h"

#define SHADOW_BLUR 16
#define SHADOW_PAD (SHADOW_BLUR + 8)
#define SHADOW_COLOR 0x50000000u /* black, a third opaque, premultiplied */

void scene_init(struct scene *s, struct canvas back, const struct canvas *wallpaper) {
    memset(s, 0, sizeof *s);
    s->back = back;
    s->wallpaper = wallpaper;
    s->glass = (struct canvas_glass){.patch = 64, .blur = 20, .whiten = 60, .grey = 40};
    s->radius = 12;
    s->next_id = 1;
    scene_damage(s, (struct canvas_rect){0, 0, back.width, back.height});
}

/* ── damage ───────────────────────────────────────────────────────────────── */

void scene_damage_from(struct scene *s, struct canvas_rect r, int32_t origin) {
    r = rect_intersect(r, (struct canvas_rect){0, 0, s->back.width, s->back.height});
    if (rect_empty(r)) {
        return;
    }
    for (uint32_t i = 0; i < s->damaged; i++) {
        if (rect_overlaps(s->damage[i], r)) { /* merged: fewer, larger passes, from the lower layer */
            struct canvas_rect merged = rect_union(s->damage[i], r);
            int32_t lowest = s->origin[i] < origin ? s->origin[i] : origin;
            s->damaged--;
            s->damage[i] = s->damage[s->damaged], s->origin[i] = s->origin[s->damaged];
            scene_damage_from(s, merged, lowest);
            return;
        }
    }
    if (s->damaged == SCENE_DAMAGE_MAX) {
        uint32_t last = s->damaged - 1u;
        s->damage[last] = rect_union(s->damage[last], r);
        s->origin[last] = s->origin[last] < origin ? s->origin[last] : origin;
        return;
    }
    s->damage[s->damaged] = r, s->origin[s->damaged] = origin;
    s->damaged++;
}

void scene_damage(struct scene *s, struct canvas_rect r) {
    scene_damage_from(s, r, -1);
}

/* What a window covers on the screen, its shadow included. */
static struct canvas_rect footprint(const struct window *w) {
    return rect_grow(w->at, w->shadow_pad);
}

struct canvas_rect scene_footprint(const struct window *w) {
    return footprint(w);
}

/* ── windows ──────────────────────────────────────────────────────────────── */

static struct window *find(struct scene *s, uint32_t id) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        if (id != 0 && s->window[i].id == id) {
            return &s->window[i];
        }
    }
    return NULL;
}

static int32_t slot_of(const struct scene *s, const struct window *w) {
    return (int32_t)(w - s->window);
}

static bool make_canvas(struct canvas *c, int32_t w, int32_t h) {
    c->px = calloc((size_t)w * (size_t)h, sizeof *c->px);
    c->width = w, c->height = h, c->stride = w;
    return c->px != NULL;
}

static void free_window(struct window *w) {
    if (!w->external) {
        free(w->surface.px);
    }
    free(w->glass.px);
    free(w->shadow.px);
    free(w->frame.px);
    free(w->patch.px);
    memset(w, 0, sizeof *w);
}

/* The shadow drawn into its canvas, of the window's shape: a rounded
 * rectangle, or the tab and the body. */
static bool draw_shadow(const struct scene *s, struct window *w) {
    w->shadow_stamp++;
    canvas_fill(&w->shadow, (struct canvas_rect){0, 0, w->shadow.width, w->shadow.height}, 0);
    if (w->tab.height == 0) {
        return canvas_shadow(&w->shadow, (struct canvas_rect){SHADOW_PAD, SHADOW_PAD + 6, w->at.w, w->at.h}, s->radius,
                             SHADOW_BLUR, SHADOW_COLOR) == 0;
    }
    return canvas_tab_shadow(&w->shadow, SHADOW_PAD, SHADOW_PAD + 6, w->at.w, w->at.h, &w->tab, s->radius,
                             SHADOW_BLUR, SHADOW_COLOR) == 0;
}

/* Its shadow, made now (once per size and shape), kept. */
static bool make_shadow(struct scene *s, struct window *w) {
    w->shadow_pad = SHADOW_PAD;
    return make_canvas(&w->shadow, w->at.w + 2 * SHADOW_PAD, w->at.h + 2 * SHADOW_PAD) && draw_shadow(s, w);
}

bool scene_window_contains(const struct window *w, int32_t x, int32_t y) {
    int32_t wx = x - w->at.x, wy = y - w->at.y;
    if (w->bare && !rect_empty(w->inner)) {
        return wx >= w->inner.x && wy >= w->inner.y && wx < w->inner.x + w->inner.w && wy < w->inner.y + w->inner.h;
    }
    if (w->tab.height == 0) {
        return wx >= 0 && wy >= 0 && wx < w->at.w && wy < w->at.h;
    }
    return canvas_tab_contains(&w->tab, w->at.w, w->at.h, wx, wy);
}

static struct window *free_slot(struct scene *s) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        if (s->window[i].id == 0) {
            return &s->window[i];
        }
    }
    return NULL;
}

/* The window's own memory made (glass, shadow, frame when asked), and it put on
 * top: its id, or 0 with everything let go. */
static uint32_t place(struct scene *s, struct window *w, bool framed) {
    if (!make_canvas(&w->glass, w->at.w, w->at.h) || !make_shadow(s, w) ||
        (framed && !make_canvas(&w->frame, w->at.w, w->at.h))) {
        free_window(w);
        return 0;
    }
    w->id = s->next_id++;
    w->glass_stale = true;
    s->order[s->windows++] = (uint32_t)slot_of(s, w);
    scene_damage_from(s, footprint(w), (int32_t)s->windows - 1);
    return w->id;
}

static bool size_ok(struct canvas_rect at) {
    return !rect_empty(at) && at.w <= 8192 && at.h <= 8192;
}

uint32_t scene_open(struct scene *s, struct canvas_rect at) {
    struct window *w = size_ok(at) ? free_slot(s) : NULL;
    if (w == NULL) {
        return 0;
    }
    w->at = at;
    if (!make_canvas(&w->surface, at.w, at.h)) {
        free_window(w);
        return 0;
    }
    return place(s, w, false);
}

uint32_t scene_open_on(struct scene *s, struct canvas_rect at, struct canvas surface, bool framed) {
    struct window *w = size_ok(at) && surface.width == at.w && surface.height == at.h ? free_slot(s) : NULL;
    if (w == NULL) {
        return 0;
    }
    w->at = at, w->surface = surface, w->external = true;
    return place(s, w, framed);
}

static uint32_t position_of(const struct scene *s, uint32_t slot);

/* The window's own memory for size (w, h), made into `into`: glass, shadow and
 * a frame when it had one. False with nothing made. */
static bool remake(struct scene *s, const struct window *w, int32_t width, int32_t height, struct window *into) {
    *into = *w;
    into->at.w = width, into->at.h = height;
    into->glass = into->shadow = into->frame = (struct canvas){0};
    if (w->bare) {
        return true; /* nothing of its own to make */
    }
    if (make_canvas(&into->glass, width, height) && make_shadow(s, into) &&
        (w->frame.px == NULL || make_canvas(&into->frame, width, height))) {
        return true;
    }
    free(into->glass.px), free(into->shadow.px), free(into->frame.px);
    return false;
}

int scene_show(struct scene *s, uint32_t id, struct canvas surface, bool opaque, struct canvas_rect changed) {
    struct window *w = find(s, id);
    if (w == NULL || !w->external || surface.width != w->surface.width || surface.height != w->surface.height) {
        return -1;
    }
    w->surface = surface;
    w->opaque = opaque;
    scene_window_changed(s, id, changed);
    return 0;
}

int scene_resize(struct scene *s, uint32_t id, struct canvas surface) {
    struct window *w = find(s, id);
    struct window fresh;
    if (w == NULL || !w->external || !size_ok((struct canvas_rect){0, 0, surface.width, surface.height}) ||
        !remake(s, w, surface.width, surface.height, &fresh)) {
        return -1;
    }
    scene_damage_from(s, footprint(w), (int32_t)position_of(s, (uint32_t)slot_of(s, w)) - 1);
    free(w->glass.px), free(w->shadow.px), free(w->frame.px);
    *w = fresh;
    w->surface = surface;
    w->glass_stale = true;
    scene_damage_from(s, footprint(w), (int32_t)position_of(s, (uint32_t)slot_of(s, w)));
    return 0;
}

void scene_set_tab(struct scene *s, uint32_t id, struct canvas_tab tab) {
    struct window *w = find(s, id);
    if (w == NULL || w->bare || (w->tab.width == tab.width && w->tab.height == tab.height && w->tab.flare == tab.flare &&
                      w->tab.corner == tab.corner)) {
        return;
    }
    w->tab = tab;
    (void)draw_shadow(s, w); /* the canvas is the window's size, whatever its shape */
    w->glass_stale = true;
    scene_damage_from(s, footprint(w), (int32_t)position_of(s, (uint32_t)slot_of(s, w)) - 1);
}

void scene_set_bare(struct scene *s, uint32_t id) {
    struct window *w = find(s, id);
    if (w == NULL || w->bare) {
        return;
    }
    scene_damage_from(s, footprint(w), (int32_t)position_of(s, (uint32_t)slot_of(s, w)) - 1);
    free(w->glass.px), free(w->shadow.px), free(w->frame.px);
    w->glass = w->shadow = w->frame = (struct canvas){0};
    w->shadow_pad = 0, w->tab = (struct canvas_tab){0};
    w->glass_stale = false, w->glass_opaque = false, w->bare = true;
}

void scene_set_veil(struct scene *s, canvas_color veil) {
    if (s->veil == veil) {
        return;
    }
    s->veil = veil;
    for (uint32_t k = 0; k < s->windows; k++) {
        struct window *w = &s->window[s->order[k]];
        w->glass_stale = !w->bare;
        scene_damage_from(s, footprint(w), (int32_t)k - 1);
    }
}

void scene_set_inner(struct scene *s, uint32_t id, struct canvas_rect inner) {
    struct window *w = find(s, id);
    if (w != NULL && w->bare) {
        w->inner = rect_intersect(inner, (struct canvas_rect){0, 0, w->at.w, w->at.h});
    }
}

void scene_hide(struct scene *s, uint32_t id, bool hidden) {
    struct window *w = find(s, id);
    if (w == NULL || w->hidden == hidden) {
        return;
    }
    w->hidden = hidden;
    scene_damage_from(s, footprint(w), (int32_t)position_of(s, (uint32_t)slot_of(s, w)) - 1);
}

int scene_place(const struct scene *s, uint32_t id, struct canvas_rect *at) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        if (id != 0 && s->window[i].id == id) {
            *at = s->window[i].at;
            return 0;
        }
    }
    return -1;
}

struct canvas *scene_frame(struct scene *s, uint32_t id) {
    struct window *w = find(s, id);
    if (w != NULL && w->frame.px != NULL) {
        w->frame_stamp++; /* whoever asks is about to draw into it */
        return &w->frame;
    }
    return NULL;
}

struct canvas *scene_surface(struct scene *s, uint32_t id) {
    struct window *w = find(s, id);
    return w != NULL ? &w->surface : NULL;
}

/* Where window slot `slot` is in the order, or the count when it is not. */

/* One more part of w drawn: joined to a part it overlaps, kept apart
 * otherwise, and joined to the last when there is no room for another. */
static void note_changed(struct window *w, struct canvas_rect part) {
    if (rect_empty(part)) {
        return;
    }
    for (uint32_t i = 0; i < w->nchanged; i++) {
        if (rect_overlaps(w->changed[i], part)) {
            w->changed[i] = rect_union(w->changed[i], part);
            return;
        }
    }
    if (w->nchanged < SCENE_CHANGED_MAX) {
        w->changed[w->nchanged++] = part;
    } else {
        w->changed[SCENE_CHANGED_MAX - 1u] = rect_union(w->changed[SCENE_CHANGED_MAX - 1u], part);
    }
}

void scene_window_changed(struct scene *s, uint32_t id, struct canvas_rect inside) {
    struct window *w = find(s, id);
    if (w != NULL) {
        inside = rect_intersect(inside, (struct canvas_rect){0, 0, w->at.w, w->at.h});
        note_changed(w, inside);
        scene_damage_from(s, (struct canvas_rect){w->at.x + inside.x, w->at.y + inside.y, inside.w, inside.h},
                          (int32_t)position_of(s, (uint32_t)slot_of(s, w)));
    }
}

void scene_say(struct scene *s, uint32_t id, const struct canvas_list *said, bool unpainted) {
    struct window *w = find(s, id);
    if (w != NULL) {
        w->said = said, w->unpainted = said != NULL && unpainted;
        w->said_pixels = said != NULL && canvas_list_has_pixels(said);
        scene_window_changed(s, id, (struct canvas_rect){0, 0, w->at.w, w->at.h});
    }
}

/* All of `from` copied over `to` (the same size), whatever its pixels' alpha. */
static void canvas_copy_any(struct canvas *to, const struct canvas *from) {
    for (int32_t y = 0; y < to->height && y < from->height; y++) {
        memcpy(to->px + (int64_t)y * to->stride, from->px + (int64_t)y * from->stride,
               (size_t)(to->width < from->width ? to->width : from->width) * sizeof *to->px);
    }
}

void scene_say_panel(struct scene *s, const struct canvas *glass, const struct canvas_list *said, bool glass_changed) {
    bool both = glass != NULL && said != NULL && s->panel != NULL;
    s->panel_glass = both ? glass : NULL, s->panel_said = both ? said : NULL;
    s->panel_glass_stamp += both && glass_changed ? 1u : 0u;
    s->panel_unpainted = both;
}

/* The panel's pixels made what was said: its glass, then its list over it. Whether they were behind. */
static bool paint_the_panel(struct scene *s) {
    struct canvas panel;
    if (!s->panel_unpainted || s->panel == NULL || s->panel_glass == NULL || s->panel_said == NULL) {
        return false;
    }
    panel = *s->panel;
    canvas_copy_any(&panel, s->panel_glass);
    canvas_list_replay(s->panel_said, &panel, s->fonts, s->font_count);
    s->panel_unpainted = false;
    scene_damage_from(s, s->panel_at, s->panel_under ? -1 : (int32_t)SCENE_WINDOWS_MAX);
    return true;
}

bool scene_has_unpainted(const struct scene *s) {
    if (s->panel_unpainted) {
        return true;
    }
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        if (s->window[i].id != 0 && s->window[i].unpainted) {
            return true;
        }
    }
    return false;
}

void scene_set_fonts(struct scene *s, const struct canvas_font *const *fonts, uint32_t font_count) {
    s->fonts = fonts, s->font_count = fonts != NULL ? font_count : 0;
}

/* w's pixels made what it said, if they are behind. Whether they were. */
static bool paint_what_was_said(struct scene *s, struct window *w) {
    if (w->id == 0 || !w->unpainted || w->said == NULL || w->surface.px == NULL) {
        return false;
    }
    canvas_list_replay(w->said, &w->surface, s->fonts, s->font_count);
    w->unpainted = false;
    return true;
}

uint32_t scene_paint_said(struct scene *s) {
    uint32_t painted = paint_the_panel(s) ? 1u : 0u;
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        struct window *w = &s->window[i];
        if (paint_what_was_said(s, w)) {
            scene_window_changed(s, w->id, (struct canvas_rect){0, 0, w->at.w, w->at.h});
            painted++;
        }
    }
    return painted;
}

static uint32_t position_of(const struct scene *s, uint32_t slot) {
    uint32_t i = 0;
    while (i < s->windows && s->order[i] != slot) {
        i++;
    }
    return i;
}

void scene_move(struct scene *s, uint32_t id, int32_t x, int32_t y) {
    struct window *w = find(s, id);
    int32_t layer;
    if (w == NULL || (w->at.x == x && w->at.y == y)) {
        return;
    }
    layer = (int32_t)position_of(s, (uint32_t)slot_of(s, w));
    if (w->hidden) {
        w->at.x = x, w->at.y = y; /* on its own plane: nothing composed moves */
        w->glass_stale = true;
        return;
    }
    scene_damage_from(s, footprint(w), layer);
    w->at.x = x, w->at.y = y;
    w->glass_stale = true; /* the lens slides: what is under it is new */
    scene_damage_from(s, footprint(w), layer);
}

void scene_raise(struct scene *s, uint32_t id) {
    struct window *w = find(s, id);
    uint32_t at;
    if (w == NULL) {
        return;
    }
    at = position_of(s, (uint32_t)slot_of(s, w));
    if (at + 1u >= s->windows) {
        return; /* not there, or on top already */
    }
    memmove(&s->order[at], &s->order[at + 1u], (s->windows - at - 1u) * sizeof s->order[0]);
    s->order[s->windows - 1u] = (uint32_t)slot_of(s, w);
    w->glass_stale = true; /* more is below it now */
    scene_damage_from(s, footprint(w), (int32_t)at);
}

void scene_close(struct scene *s, uint32_t id) {
    struct window *w = find(s, id);
    uint32_t at;
    if (w == NULL) {
        return;
    }
    at = position_of(s, (uint32_t)slot_of(s, w));
    if (at >= s->windows) {
        return;
    }
    /* From one layer lower: the windows above move down a place, and the
     * one that takes this place must still count it as below. */
    scene_damage_from(s, footprint(w), (int32_t)at - 1);
    memmove(&s->order[at], &s->order[at + 1u], (s->windows - at - 1u) * sizeof s->order[0]);
    s->windows--;
    free_window(w);
}

void scene_close_all(struct scene *s) {
    while (s->windows != 0) {
        scene_close(s, s->window[s->order[s->windows - 1u]].id);
    }
}

/* ── composition ──────────────────────────────────────────────────────────── */

/* Where a composition lands: a canvas whose (0, 0) is the screen's (ox, oy). */
struct target {
    struct canvas *c;
    int32_t ox, oy;
};

/* src, placed at (x, y) on the screen, drawn over the target where it lies
 * inside `clip`. */
static void draw_clipped(const struct target *t, struct canvas_rect clip, const struct canvas *src, int32_t x,
                         int32_t y) {
    struct canvas_rect part = rect_intersect(clip, (struct canvas_rect){x, y, src->width, src->height});
    if (!rect_empty(part)) {
        canvas_draw(t->c, part.x - t->ox, part.y - t->oy, src,
                    (struct canvas_rect){part.x - x, part.y - y, part.w, part.h}, 255);
    }
}

/* A surface whose fourth byte is no alpha, put where it goes as it is. */
static void copy_clipped(const struct target *t, struct canvas_rect clip, const struct canvas *src, int32_t x,
                         int32_t y) {
    struct canvas_rect part = rect_intersect(clip, (struct canvas_rect){x, y, src->width, src->height});
    if (!rect_empty(part)) {
        canvas_copy(t->c, part.x - t->ox, part.y - t->oy, src, (struct canvas_rect){part.x - x, part.y - y, part.w, part.h});
    }
}

#define CORNER_MAX 32 /* the largest corner radius a program's surface is shaped to */

/* One bottom corner square of a program's surface, at window (cx, cy), drawn
 * through the glass's own coverage there: the program fills its whole
 * rectangle, and would otherwise show square through the rounded frame. */
static void draw_shaped_corner(const struct target *t, struct canvas_rect clip, const struct window *w, int32_t cx,
                               int32_t cy, int32_t r) {
    uint32_t px[CORNER_MAX * CORNER_MAX];
    struct canvas piece = {px, r, r, r};
    for (int32_t y = 0; y < r; y++) {
        for (int32_t x = 0; x < r; x++) {
            uint32_t a = w->glass.px[(cy + y) * w->glass.stride + cx + x] >> 24;
            uint32_t p = w->surface.px[(cy + y) * w->surface.stride + cx + x] | (w->opaque ? 0xff000000u : 0u);
            px[y * r + x] = ((p >> 24) * a / 255u) << 24 | ((p >> 16 & 0xffu) * a / 255u) << 16 |
                            ((p >> 8 & 0xffu) * a / 255u) << 8 | (p & 0xffu) * a / 255u;
        }
    }
    draw_clipped(t, clip, &piece, w->at.x + cx, w->at.y + cy);
}

/* A program's surface (whose pixels the server did not shape): only the body
 * below its tab, and the body's three round corners (top right and both at
 * the foot; the top left meets the tab) through the frame's roundness. */
static void draw_program_surface(const struct target *t, struct canvas_rect clip, const struct window *w, int32_t r) {
    int32_t top = w->at.y + w->tab.height, foot = w->at.y + w->at.h - r;
    const struct canvas_rect whole[3] = {{w->at.x, top, w->at.w - r, r},
                                         {w->at.x, top + r, w->at.w, foot - top - r},
                                         {w->at.x + r, foot, w->at.w - 2 * r, r}};
    for (uint32_t i = 0; i < 3; i++) {
        (w->opaque ? copy_clipped : draw_clipped)(t, rect_intersect(clip, whole[i]), &w->surface, w->at.x, w->at.y);
    }
    draw_shaped_corner(t, clip, w, w->at.w - r, w->tab.height, r);
    draw_shaped_corner(t, clip, w, 0, w->at.h - r, r);
    draw_shaped_corner(t, clip, w, w->at.w - r, w->at.h - r, r);
}

/* Whether w's surface is a program's under a tab, small enough corners and
 * a glass to take their shape from. */
static bool shaped_by_server(const struct window *w, int32_t r) {
    return w->external && w->tab.height != 0 && r > 0 && r <= CORNER_MAX && w->glass.px != NULL &&
           w->surface.px != NULL && w->at.w > 2 * r && w->at.h > w->tab.height + 2 * r &&
           w->surface.width >= w->at.w && w->surface.height >= w->at.h;
}

/* Whether everything inside `clip` is covered by w's opaque body: its
 * shadow and glass there are hidden, and blending them would only cost (a
 * film in a GPU-drawn window changes nothing but its own rectangle). */
static bool hidden_by_its_body(const struct window *w, struct canvas_rect clip, int32_t r) {
    int32_t top = w->at.y + w->tab.height + r, foot = w->at.y + w->at.h - r;
    return w->opaque && shaped_by_server(w, r) && clip.x >= w->at.x && clip.x + clip.w <= w->at.x + w->at.w &&
           clip.y >= top && clip.y + clip.h <= foot;
}

/* One channel pair of a patch's pixel between two neighbours, `f` of 256 of the way. */
static uint32_t between(uint32_t a, uint32_t b, uint32_t f) {
    uint32_t odd = ((a >> 8 & 0xff00ffu) * (256u - f) + (b >> 8 & 0xff00ffu) * f) & 0xff00ff00u;
    uint32_t even = (((a & 0xff00ffu) * (256u - f) + (b & 0xff00ffu) * f) >> 8) & 0xff00ffu;
    return odd | even;
}

/* The patch's colour at (u, v), in 256ths of its pixels, between the four pixels around: as a stretch reads it. */
static uint32_t patch_at(const struct canvas *patch, int32_t u, int32_t v) {
    int32_t x = u < 0 ? 0 : u >> 8, y = v < 0 ? 0 : v >> 8;
    int32_t x1 = x + 1 < patch->width ? x + 1 : patch->width - 1, y1 = y + 1 < patch->height ? y + 1 : patch->height - 1;
    uint32_t fx = u < 0 ? 0u : (uint32_t)u & 255u, fy = v < 0 ? 0u : (uint32_t)v & 255u;
    const uint32_t *row = patch->px + (size_t)(y < patch->height ? y : patch->height - 1) * (size_t)patch->stride;
    const uint32_t *below = patch->px + (size_t)y1 * (size_t)patch->stride;
    x = x < patch->width ? x : patch->width - 1;
    return between(between(row[x], row[x1], fx), between(below[x], below[x1], fx), fy);
}

/* With patches only, no window has its glass whole, and the lens of a window
 * above needs the glass of the windows below it where its own patch is cut:
 * that part, some thousands of pixels, is made here from the lower window's
 * patch as the composer makes it (stretched, its veil over it under a tab).
 * The window's outline is not cut: what is made is blurred into a lens. */
static void draw_glass_from_patch(const struct scene *s, const struct target *t, struct canvas_rect clip,
                                  const struct window *w) {
    static uint32_t made_px[CANVAS_GLASS_PATCH_MAX * CANVAS_GLASS_PATCH_MAX];
    struct canvas_rect part = rect_intersect(clip, w->at);
    struct canvas made = {made_px, part.w, part.h, part.w};
    canvas_color veil = w->tab.height > 0 ? s->veil : 0u;
    if (rect_empty(part) || w->patch.px == NULL || part.w * part.h > CANVAS_GLASS_PATCH_MAX * CANVAS_GLASS_PATCH_MAX) {
        return;
    }
    for (int32_t y = 0; y < part.h; y++) {
        int32_t v = ((part.y + y - w->at.y) * 512 + 256) * w->patch.height / (2 * w->at.h) - 128;
        for (int32_t x = 0; x < part.w; x++) {
            int32_t u = ((part.x + x - w->at.x) * 512 + 256) * w->patch.width / (2 * w->at.w) - 128;
            made_px[y * part.w + x] = canvas_over(veil, patch_at(&w->patch, u, v));
        }
    }
    draw_clipped(t, clip, &made, part.x, part.y);
}

static void draw_window(const struct scene *s, const struct target *t, struct canvas_rect clip, const struct window *w) {
    int32_t radius = s->radius;
    if (!hidden_by_its_body(w, clip, radius)) {
        draw_clipped(t, clip, &w->shadow, w->at.x - w->shadow_pad, w->at.y - w->shadow_pad);
        if (s->patches_only) {
            draw_glass_from_patch(s, t, clip, w);
        } else {
            draw_clipped(t, clip, &w->glass, w->at.x, w->at.y);
        }
    }
    if (shaped_by_server(w, radius)) {
        draw_program_surface(t, clip, w, radius);
    } else {
        draw_clipped(t, clip, &w->surface, w->at.x, w->at.y);
    }
    if (w->frame.px != NULL) {
        draw_clipped(t, clip, &w->frame, w->at.x, w->at.y);
    }
}

/* Where window w hides everything below it: its glass between the corner
 * rows, when the glass is opaque there; empty otherwise. */
static struct canvas_rect opaque_band(const struct scene *s, const struct window *w) {
    if (!w->glass_opaque || w->glass_stale || w->hidden) {
        return (struct canvas_rect){0, 0, 0, 0};
    }
    return (struct canvas_rect){w->at.x, w->at.y + w->tab.height + s->radius, w->at.w,
                                w->at.h - w->tab.height - 2 * s->radius};
}

/* The topmost window below order index `upto` that hides part of `clip`, or
 * -1 when none does. */
static int32_t topmost_hiding(const struct scene *s, struct canvas_rect clip, uint32_t upto) {
    for (uint32_t i = upto; i-- > 0;) {
        if (rect_overlaps(opaque_band(s, &s->window[s->order[i]]), clip)) {
            return (int32_t)i;
        }
    }
    return -1;
}

static void draw_windows(const struct scene *s, const struct target *t, struct canvas_rect clip, uint32_t from,
                         uint32_t upto) {
    for (uint32_t i = from; i < upto; i++) {
        const struct window *w = &s->window[s->order[i]];
        if (!w->hidden && rect_overlaps(footprint(w), clip)) {
            draw_window(s, t, clip, w);
        }
    }
}

/* The wallpaper and the windows below order index `upto`, inside `clip`.
 *
 * **Nothing is drawn where it would be hidden** (measured: a moving window
 * composed a third of its pixels three times over). The topmost window that
 * hides part of clip has everything below it drawn only around what it hides;
 * it and those above it are then drawn over all of clip. */
static void compose_region(const struct scene *s, const struct target *t, struct canvas_rect clip, uint32_t upto) {
    int32_t j = topmost_hiding(s, clip, upto);
    struct canvas_rect paper, around[4];
    if (j >= 0) {
        uint32_t n = rect_subtract(clip, opaque_band(s, &s->window[s->order[j]]), around);
        for (uint32_t i = 0; i < n; i++) {
            compose_region(s, t, around[i], (uint32_t)j);
        }
        draw_windows(s, t, clip, (uint32_t)j, upto);
        return;
    }
    paper = rect_intersect(clip, (struct canvas_rect){0, 0, s->wallpaper->width, s->wallpaper->height});
    canvas_copy(t->c, paper.x - t->ox, paper.y - t->oy, s->wallpaper, paper); /* opaque: copied, not blended */
    if (s->panel != NULL && s->panel_under) {
        draw_clipped(t, clip, s->panel, s->panel_at.x, s->panel_at.y);
    }
    draw_windows(s, t, clip, 0, upto);
}

/* Whether r lies wholly on the screen: a patch cut there is all opaque. */
static bool wholly_on_screen(const struct scene *s, struct canvas_rect r) {
    struct canvas_rect on = rect_intersect(r, (struct canvas_rect){0, 0, s->wallpaper->width, s->wallpaper->height});
    return !rect_empty(r) && on.w == r.w && on.h == r.h;
}

/* The finished patch scaled to the window, veiled under a tab, and cut to the window's shape. */
static void glass_from(const struct scene *s, struct window *w, const struct canvas *patch) {
    canvas_scale(&w->glass, (struct canvas_rect){0, 0, w->at.w, w->at.h}, patch,
                 (struct canvas_rect){0, 0, patch->width, patch->height});
    if (w->tab.height > 0) {
        canvas_fill_over(&w->glass, (struct canvas_rect){0, 0, w->at.w, w->at.h}, s->veil);
        canvas_tab_shape(&w->glass, &w->tab, s->radius);
    } else {
        canvas_round_corners(&w->glass, s->radius);
    }
}

/* The finished patch kept as it is, for a composer that makes the glass from it. */
static void keep_the_patch(struct window *w, const struct canvas *patch) {
    size_t n = (size_t)patch->width * (size_t)patch->height;
    if (w->patch.px == NULL || w->patch.width != patch->width || w->patch.height != patch->height) {
        free(w->patch.px);
        w->patch = (struct canvas){malloc(n * sizeof *w->patch.px), patch->width, patch->height, patch->width};
    }
    for (int32_t y = 0; w->patch.px != NULL && y < patch->height; y++) {
        memcpy(w->patch.px + (size_t)y * (size_t)patch->width, patch->px + (size_t)y * (size_t)patch->stride,
               (size_t)patch->width * sizeof *w->patch.px);
    }
}

/* Window at order index k made glass again: its patch composed from what is
 * below it only (at patch size: 64 x 64 at most here), made glass, scaled to
 * the window and its corners rounded. Its whole rectangle is then damaged:
 * the lens magnifies, so a change under the patch moves every pixel. */
/* The windows below order index k that lie under `cut` and whose pixels are behind what they
 * said: painted, since a glass patch is composed from pixels. Nothing is damaged: what is shown
 * of them is their list either way. */
static void paint_what_lies_under(struct scene *s, struct canvas_rect cut, uint32_t k) {
    for (uint32_t i = 0; i < k; i++) {
        struct window *below = &s->window[s->order[i]];
        if (below->unpainted && rect_overlaps(below->at, cut)) {
            (void)paint_what_was_said(s, below);
        }
    }
}

static void refresh_glass(struct scene *s, uint32_t k) {
    static uint32_t patch_px[CANVAS_GLASS_PATCH_MAX * CANVAS_GLASS_PATCH_MAX];
    struct window *w = &s->window[s->order[k]];
    struct canvas_rect cut = canvas_glass_cut(w->at, &s->glass);
    struct canvas patch = {patch_px, cut.w, cut.h, cut.w};
    const struct target t = {&patch, cut.x, cut.y};
    canvas_fill(&patch, (struct canvas_rect){0, 0, cut.w, cut.h}, 0);
    paint_what_lies_under(s, cut, k);
    compose_region(s, &t, cut, k);
    (void)canvas_glass_finish(&patch, w->at, &s->glass);
    if (s->patches_only) {
        keep_the_patch(w, &patch);
    } else {
        glass_from(s, w, &patch);
    }
    w->glass_stale = false;
    w->glass_stamp++;
    w->glass_opaque = wholly_on_screen(s, cut);
    scene_damage_from(s, w->at, (int32_t)k);
}

/* Whether damage from below layer k lies over r. */
static bool damage_below_touches(const struct scene *s, struct canvas_rect r, int32_t k) {
    for (uint32_t i = 0; i < s->damaged; i++) {
        if (s->origin[i] < k && rect_overlaps(s->damage[i], r)) {
            return true;
        }
    }
    return false;
}

/* Bottom up: a window whose patch lies under damage is made glass again,
 * which damages it, which the windows above then see. */
static void refresh_glasses(struct scene *s) {
    for (uint32_t k = 0; k < s->windows; k++) {
        struct window *w = &s->window[s->order[k]];
        if (w->hidden || w->bare) {
            continue; /* made again when it comes back; a bare window has none */
        }
        if (w->glass_stale || damage_below_touches(s, canvas_glass_cut(w->at, &s->glass), (int32_t)k)) {
            refresh_glass(s, k);
        }
    }
}

static double clock_of(const struct scene *s) {
    return s->clock != NULL ? s->clock() : 0.0;
}

/* One damaged rectangle composed, then shown; the time of each counted. */
static void compose_one(struct scene *s, struct canvas_rect r, void (*show)(void *ctx, struct canvas_rect r),
                        void *ctx) {
    const struct target t = {&s->back, 0, 0};
    double from = clock_of(s), mid;
    compose_region(s, &t, r, s->windows);
    if (s->panel != NULL && !s->panel_under) {
        draw_clipped(&t, r, s->panel, s->panel_at.x, s->panel_at.y);
    }
    mid = clock_of(s);
    show(ctx, r);
    s->spent_compose += mid - from, s->spent_show += clock_of(s) - mid;
    s->pixels += (uint64_t)r.w * (uint64_t)r.h;
}

void scene_lower(struct scene *s, uint32_t id) {
    struct window *w = find(s, id);
    uint32_t at = w != NULL ? position_of(s, (uint32_t)slot_of(s, w)) : 0u;
    if (w == NULL || at == 0u || at >= s->windows) {
        return; /* not there, or at the bottom already */
    }
    memmove(&s->order[1], &s->order[0], at * sizeof s->order[0]);
    s->order[0] = (uint32_t)slot_of(s, w);
    w->glass_stale = true; /* less is below it now */
    scene_damage_from(s, footprint(w), -1);
}

struct canvas_rect scene_zoom_area(const struct scene *s) {
    return (struct canvas_rect){0, 0, s->back.width, s->back.height};
}

void scene_set_panel_under(struct scene *s, bool under) {
    s->panel_under = under;
    scene_damage(s, s->panel_at);
}

struct canvas_rect scene_opaque_band(const struct scene *s, const struct window *w) {
    return opaque_band(s, w);
}

bool scene_shaped_by_server(const struct window *w, int32_t r) {
    return shaped_by_server(w, r);
}

static bool inside(struct canvas_rect r, struct canvas_rect of) {
    return r.x >= of.x && r.y >= of.y && r.x + r.w <= of.x + of.w && r.y + r.h <= of.y + of.h;
}

/* Whether r lies wholly in the opaque band of the topmost window whose footprint it touches. */
static bool plain_under_one_window(const struct scene *s, struct canvas_rect r) {
    if (s->panel != NULL && !s->panel_under && rect_overlaps(s->panel_at, r)) {
        return false;
    }
    for (uint32_t i = s->windows; i-- > 0;) {
        const struct window *w = &s->window[s->order[i]];
        if (!w->hidden && rect_overlaps(footprint(w), r)) {
            return inside(r, opaque_band(s, w));
        }
    }
    return false; /* the bare desktop: the wallpaper and what lies on it are the GPU's */
}

bool scene_small_and_plain(const struct scene *s, int64_t most) {
    int64_t pixels = 0;
    for (uint32_t i = 0; i < s->damaged; i++) {
        pixels += (int64_t)s->damage[i].w * s->damage[i].h;
        if (pixels > most || !plain_under_one_window(s, s->damage[i])) {
            return false;
        }
    }
    return s->damaged != 0u;
}

uint32_t scene_compose_plain(struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx) {
    uint32_t n = s->damaged;
    for (uint32_t i = 0; i < n; i++) {
        compose_one(s, s->damage[i], show, ctx);
    }
    s->damaged = 0;
    return n;
}

void scene_patches_only(struct scene *s, bool on) {
    if (s->patches_only == on) {
        return;
    }
    s->patches_only = on;
    for (uint32_t k = 0; k < s->windows; k++) {
        struct window *w = &s->window[s->order[k]];
        w->glass_stale = !w->bare; /* what is kept is the other kind */
        scene_damage_from(s, footprint(w), (int32_t)k - 1);
    }
}

void scene_taken(struct scene *s, uint32_t slot) {
    if (slot < SCENE_WINDOWS_MAX) {
        s->window[slot].nchanged = 0;
    }
}

uint32_t scene_prepare(struct scene *s) {
    double from = clock_of(s);
    refresh_glasses(s);
    s->spent_glass += clock_of(s) - from;
    return s->damaged;
}

void scene_composed(struct scene *s) {
    s->damaged = 0;
}

uint32_t scene_compose(struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx) {
    double from = clock_of(s);
    uint32_t n;
    scene_patches_only(s, false); /* composing here needs every glass whole */
    refresh_glasses(s);
    s->spent_glass += clock_of(s) - from;
    n = s->damaged;
    for (uint32_t i = 0; i < n; i++) {
        compose_one(s, s->damage[i], show, ctx);
    }
    s->damaged = 0;
    return n;
}
