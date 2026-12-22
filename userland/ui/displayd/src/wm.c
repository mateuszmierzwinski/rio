#include "wm.h"

#include "chrome.h"
#include "rects.h"

#define LEFT 1u

uint32_t wm_window_at(const struct scene *s, int32_t x, int32_t y) {
    for (uint32_t i = s->windows; i-- > 0;) {
        const struct window *w = &s->window[s->order[i]];
        if (scene_window_contains(w, x, y)) {
            return w->id;
        }
    }
    return 0;
}

static const struct window *window_of(const struct scene *s, uint32_t id) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++) {
        if (id != 0 && s->window[i].id == id) {
            return &s->window[i];
        }
    }
    return NULL;
}

/* A left press: a panel button raises its window; a window is raised and
 * focused, and a press on its title bar starts a drag. */
static void press(struct wm *w, struct scene *s) {
    uint32_t id = w->panel_button_at != NULL ? w->panel_button_at(w->ctx, w->x, w->y) : 0;
    const struct window *win;
    if (id == 0) {
        id = wm_window_at(s, w->x, w->y);
    }
    win = window_of(s, id);
    if (win == NULL) {
        w->focus = 0;
        return;
    }
    scene_raise(s, id);
    w->focus = id;
    if (!win->bare && w->y - win->at.y < CHROME_TITLE_HEIGHT && scene_window_contains(win, w->x, w->y)) {
        w->dragging = id, w->grab_x = w->x - win->at.x, w->grab_y = w->y - win->at.y;
    }
}

void wm_pointer(struct wm *w, struct scene *s, int32_t x, int32_t y, uint32_t buttons) {
    bool was_down = (w->buttons & LEFT) != 0, down = (buttons & LEFT) != 0;
    w->x = x < 0 ? 0 : x >= s->back.width ? s->back.width - 1 : x;
    w->y = y < 0 ? 0 : y >= s->back.height ? s->back.height - 1 : y;
    w->buttons = buttons;
    if (down && !was_down) {
        press(w, s);
    } else if (!down) {
        w->dragging = 0;
    } else if (w->dragging != 0) {
        scene_move(s, w->dragging, w->x - w->grab_x, w->y - w->grab_y);
    }
}

bool wm_begin_drag(struct wm *w, const struct scene *s, uint32_t id) {
    const struct window *win = window_of(s, id);
    if (win == NULL || (w->buttons & LEFT) == 0u || w->dragging != 0 || wm_window_at(s, w->x, w->y) != id) {
        return false;
    }
    w->dragging = id, w->grab_x = w->x - win->at.x, w->grab_y = w->y - win->at.y;
    return true;
}
