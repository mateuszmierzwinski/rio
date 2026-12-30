#include "shotkeys.h"

#include <stdio.h>

static const struct launch_entry open_tool = {.icon = ICON_APP, .label = "Screenshot", .argv = {SHOT_TOOL, NULL}};
static const struct launch_entry take_screen = {
    .icon = ICON_APP, .label = "Screenshot", .argv = {SHOT_TOOL, "-take", "screen", NULL}};
static const struct launch_entry take_region = {
    .icon = ICON_APP, .label = "Screenshot", .argv = {SHOT_TOOL, "-take", "region", NULL}};

enum shot_action shotkeys_action(uint32_t keysym, bool super, bool shift) {
    if (keysym == SHOT_KEY_PRINT && !super) {
        return SHOT_OPEN;
    }
    if (!super || !shift) {
        return SHOT_NOTHING;
    }
    switch (keysym) {
    case '3':
    case '#':
        return SHOT_SCREEN;
    case '4':
    case '$':
        return SHOT_REGION;
    case '5':
    case '%':
        return SHOT_OPEN;
    default:
        return SHOT_NOTHING;
    }
}

const struct launch_entry *shotkeys_entry(enum shot_action action) {
    switch (action) {
    case SHOT_OPEN:
        return &open_tool;
    case SHOT_SCREEN:
        return &take_screen;
    case SHOT_REGION:
        return &take_region;
    default:
        return NULL;
    }
}

/* Whether a window is a program's, and to be seen. */
static bool pickable(const struct window *w) {
    return w->id != 0 && !w->hidden && (w->tab.height > 0 || w->bare) && w->at.w > 0 && w->at.h > 0;
}

/* A window's own part of the screen: a program that draws its own shadow
 * says where its window is inside it. */
static struct canvas_rect seen_part(const struct window *w) {
    struct canvas_rect r = w->at;
    if (w->bare && w->inner.w > 0 && w->inner.h > 0) {
        r = (struct canvas_rect){w->at.x + w->inner.x, w->at.y + w->inner.y, w->inner.w, w->inner.h};
    }
    return r;
}

size_t shotkeys_list_windows(const struct scene *s, char *out, size_t room) {
    size_t used = 0;
    if (room == 0) {
        return 0;
    }
    out[0] = '\0';
    for (uint32_t i = s->windows; i-- > 0;) {
        const struct window *w = &s->window[s->order[i]];
        struct canvas_rect r;
        int n;
        if (!pickable(w)) {
            continue;
        }
        r = seen_part(w);
        n = snprintf(out + used, room - used, "%d %d %d %d\n", r.x, r.y, r.w, r.h);
        if (n < 0 || (size_t)n >= room - used) {
            out[used] = '\0';
            break;
        }
        used += (size_t)n;
    }
    return used;
}
