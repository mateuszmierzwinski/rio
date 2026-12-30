/* view — see view.h. */
#include "view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct size {
    int32_t w, h;
};

static const uint32_t zoom_steps[] = {250, 333, 500, 667, 750, 1000, 1250, 1500, 2000, 3000, 4000, 6000, 8000};
#define ZOOM_STEPS (sizeof zoom_steps / sizeof zoom_steps[0])

static const char *const picture_endings[] = {".png", ".jpg", ".jpeg"};

static bool is_a_side(int32_t side) {
    return side >= 1 && side <= VIEW_SIDE_MAX;
}

/* Whether there is a picture to place and a space to place it in. */
static bool can_be_drawn(const struct view *v, struct canvas_rect space) {
    return is_a_side(v->picture_w) && is_a_side(v->picture_h) && space.w > 0 && space.h > 0;
}

/* `side` times `of` over `per`, in 64 bits, 1 at the least. */
static int32_t share(int32_t side, int64_t of, int64_t per) {
    int64_t s = (int64_t)side * of / per;
    return s < 1 ? 1 : (int32_t)s;
}

/* The picture's shape as large as the space lets it be, never larger than the picture. */
static struct size fitted(const struct view *v, struct canvas_rect space) {
    struct size s = {v->picture_w, v->picture_h};
    if (s.w <= space.w && s.h <= space.h) {
        return s;
    }
    s = (struct size){space.w, share(v->picture_h, space.w, v->picture_w)};
    if (s.h > space.h) {
        s = (struct size){share(v->picture_w, space.h, v->picture_h), space.h};
    }
    return s;
}

/* How large the whole picture is drawn. Only for what can_be_drawn. */
static struct size drawn_size(const struct view *v, struct canvas_rect space) {
    if (v->zoom == VIEW_ZOOM_FIT) {
        return fitted(v, space);
    }
    return (struct size){share(v->picture_w, v->zoom, 1000), share(v->picture_h, v->zoom, 1000)};
}

static int32_t between(int64_t value, int32_t least, int32_t most) {
    return value < least ? least : value > most ? most : (int32_t)value;
}

/* The furthest a pan may go one way: what of the drawn picture the space does not hold. */
static int32_t pan_most(int32_t drawn, int32_t space) {
    return drawn > space ? drawn - space : 0;
}

struct view view_of(int32_t picture_w, int32_t picture_h) {
    return (struct view){.picture_w = picture_w, .picture_h = picture_h, .zoom = VIEW_ZOOM_FIT};
}

uint32_t view_scale(const struct view *v, struct canvas_rect space) {
    struct size s;
    int64_t scale;
    if (!can_be_drawn(v, space)) {
        return 0;
    }
    if (v->zoom != VIEW_ZOOM_FIT) {
        return v->zoom;
    }
    s = fitted(v, space);
    scale = v->picture_w >= v->picture_h ? (int64_t)s.w * 1000 / v->picture_w : (int64_t)s.h * 1000 / v->picture_h;
    return scale < 1 ? 1u : (uint32_t)scale;
}

uint32_t view_percent(uint32_t scale) {
    uint32_t percent = (uint32_t)(((uint64_t)scale + 5u) / 10u);
    return percent < 1u ? 1u : percent;
}

/* Where a drawn length begins: in the middle of the space when it fits, else moved back by the pan. */
static int32_t drawn_from(int32_t space_from, int32_t space, int32_t drawn, int32_t pan) {
    return drawn <= space ? space_from + (space - drawn) / 2 : space_from - pan;
}

struct canvas_rect view_drawn(const struct view *v, struct canvas_rect space) {
    struct size s;
    if (!can_be_drawn(v, space)) {
        return (struct canvas_rect){space.x, space.y, 0, 0};
    }
    s = drawn_size(v, space);
    return (struct canvas_rect){drawn_from(space.x, space.w, s.w, between(v->pan_x, 0, pan_most(s.w, space.w))),
                                drawn_from(space.y, space.h, s.h, between(v->pan_y, 0, pan_most(s.h, space.h))), s.w, s.h};
}

/* The pan set to (x, y), brought between the edges. True when that moved it. */
static bool pan_to(struct view *v, struct canvas_rect space, int64_t x, int64_t y) {
    struct size s = can_be_drawn(v, space) ? drawn_size(v, space) : (struct size){0, 0};
    int32_t pan_x = between(x, 0, pan_most(s.w, space.w)), pan_y = between(y, 0, pan_most(s.h, space.h));
    bool moved = pan_x != v->pan_x || pan_y != v->pan_y;
    v->pan_x = pan_x, v->pan_y = pan_y;
    return moved;
}

void view_clamp(struct view *v, struct canvas_rect space) {
    (void)pan_to(v, space, v->pan_x, v->pan_y);
}

bool view_pan_by(struct view *v, struct canvas_rect space, int32_t dx, int32_t dy) {
    return pan_to(v, space, (int64_t)v->pan_x - dx, (int64_t)v->pan_y - dy);
}

uint32_t view_zoom_step(uint32_t scale, int direction) {
    uint32_t step = direction > 0 ? VIEW_ZOOM_MAX : VIEW_ZOOM_MIN;
    for (size_t i = 0; i < ZOOM_STEPS; i++) {
        if (direction > 0 && zoom_steps[i] > scale) {
            return zoom_steps[i];
        }
        if (direction <= 0 && zoom_steps[i] < scale) {
            step = zoom_steps[i];
        }
    }
    return step;
}

/* The drawn pixel in the middle of the space one way: the picture's own middle while it fits there. */
static int64_t middle(int32_t pan, int32_t drawn, int32_t space) {
    return drawn > space ? (int64_t)pan + space / 2 : drawn / 2;
}

/* The pan that keeps the same place of the picture in the middle when its drawn length goes from `was` to `now`. */
static int64_t pan_kept(int32_t pan, int32_t was, int32_t now, int32_t space) {
    return middle(pan, was, space) * now / was - space / 2;
}

/* A zoom asked for as one that may be set: fitting, or between the least and the most. */
static uint32_t zoom_allowed(uint32_t zoom) {
    if (zoom == VIEW_ZOOM_FIT) {
        return zoom;
    }
    return zoom < VIEW_ZOOM_MIN ? VIEW_ZOOM_MIN : zoom > VIEW_ZOOM_MAX ? VIEW_ZOOM_MAX : zoom;
}

void view_zoom_to(struct view *v, struct canvas_rect space, uint32_t zoom) {
    bool drawable = can_be_drawn(v, space);
    struct size was = drawable ? drawn_size(v, space) : (struct size){1, 1}, now;
    v->zoom = zoom_allowed(zoom);
    if (!drawable) {
        v->pan_x = v->pan_y = 0;
        return;
    }
    now = drawn_size(v, space);
    (void)pan_to(v, space, pan_kept(v->pan_x, was.w, now.w, space.w), pan_kept(v->pan_y, was.h, now.h, space.h));
}

bool view_zoom_by(struct view *v, struct canvas_rect space, int direction) {
    uint32_t scale = view_scale(v, space), step = view_zoom_step(scale, direction);
    bool further = direction > 0 ? step > scale : step < scale;
    if (scale == 0 || !further) {
        return false;
    }
    view_zoom_to(v, space, step);
    return true;
}

void view_status(const struct view *v, struct canvas_rect space, uint32_t at, uint32_t count, char out[VIEW_STATUS]) {
    uint32_t place = (at < count ? at : count - 1u) + 1u;
    if (count == 0) {
        out[0] = '\0';
    } else if (!is_a_side(v->picture_w) || !is_a_side(v->picture_h)) {
        snprintf(out, VIEW_STATUS, "%u of %u", place, count);
    } else {
        snprintf(out, VIEW_STATUS, "%d \xc3\x97 %d   %u%%   %u of %u", v->picture_w, v->picture_h,
                 view_percent(view_scale(v, space)), place, count);
    }
}

/* ── the folder's pictures ─────────────────────────────────────────────── */

/* Whether `name` is something and then `ending`, capitals and small letters alike. */
static bool ends_with(const char *name, const char *ending) {
    size_t n = strlen(name), e = strlen(ending);
    return n > e && strcasecmp(name + n - e, ending) == 0;
}

bool view_is_picture(const char *name) {
    for (size_t i = 0; name != NULL && i < sizeof picture_endings / sizeof picture_endings[0]; i++) {
        if (ends_with(name, picture_endings[i])) {
            return true;
        }
    }
    return false;
}

bool view_list_add(struct view_list *l, const char *name) {
    if (!view_is_picture(name) || strlen(name) >= VIEW_NAME || l->count >= l->room) {
        return false;
    }
    snprintf(l->name[l->count++], VIEW_NAME, "%s", name);
    return true;
}

/* Names in order with capitals and small letters together; two that differ only in those, by their bytes. */
static int by_name(const void *a, const void *b) {
    int order = strcasecmp(a, b);
    return order != 0 ? order : strcmp(a, b);
}

/* Where `given` is in the list, or `count` when it is not there. */
static uint32_t place_of(const struct view_list *l, const char *given) {
    uint32_t at = 0;
    while (at < l->count && strcmp(l->name[at], given) != 0) {
        at++;
    }
    return at;
}

void view_list_settle(struct view_list *l, const char *given) {
    qsort(l->name, l->count, VIEW_NAME, by_name);
    l->at = place_of(l, given);
    if (l->at < l->count) {
        return;
    }
    l->at = 0, l->count = 0;
    if (l->room != 0 && given[0] != '\0' && strlen(given) < VIEW_NAME) {
        snprintf(l->name[0], VIEW_NAME, "%s", given);
        l->count = 1;
    }
}

uint32_t view_step(uint32_t at, uint32_t count, enum view_move move) {
    uint32_t last = count != 0 ? count - 1u : 0;
    switch (move) {
    case VIEW_PREVIOUS: return at == 0 ? 0 : (at <= last ? at - 1u : last);
    case VIEW_NEXT: return at < last ? at + 1u : last;
    case VIEW_FIRST: return 0;
    case VIEW_LAST: return last;
    }
    return at <= last ? at : last;
}

bool view_split_path(const char *path, char *dir, size_t room, const char **name) {
    const char *slash = strrchr(path, '/');
    size_t n = slash == NULL ? 1u : slash == path ? 1u : (size_t)(slash - path);
    *name = slash != NULL ? slash + 1 : path;
    if (room == 0 || n >= room || (*name)[0] == '\0') {
        return false;
    }
    memcpy(dir, slash == NULL ? "." : path, n);
    dir[n] = '\0';
    return true;
}
