#include "picker.h"

#include "keytext.h"
#include "winlist.h"

void picker_init(struct picker *p, bool by_window, const struct canvas_rect *window, uint32_t windows, int32_t width,
                 int32_t height) {
    *p = (struct picker){.window = window, .windows = windows, .width = width, .height = height, .by_window = by_window};
}

static int32_t kept_in(int32_t value, int32_t extent) {
    return value < 0 ? 0 : value >= extent ? (extent > 0 ? extent - 1 : 0) : value;
}

struct canvas_rect picker_marked(const struct picker *p) {
    struct canvas_rect marked = {0, 0, 0, 0};
    if (p->by_window) {
        return winlist_at(p->window, p->windows, p->at.x, p->at.y, p->width, p->height);
    }
    if (p->dragging) {
        (void)geom_crop(geom_of_drag(p->from, p->at), p->width, p->height, &marked);
    }
    return marked;
}

/* The button let go: a window is taken; a region is when it has an area, and marking goes on when not. */
static enum picker_outcome let_go(struct picker *p) {
    if (p->by_window) {
        return PICKER_TAKEN;
    }
    if (!p->dragging) {
        return PICKER_SAME;
    }
    if (picker_marked(p).w > 0) {
        return PICKER_TAKEN;
    }
    p->dragging = false;
    return PICKER_CHANGED;
}

enum picker_outcome picker_pointer(struct picker *p, int32_t x, int32_t y, bool down) {
    bool pressed = down && !p->was_down, released = !down && p->was_down;
    p->at = (struct geom_point){kept_in(x, p->width), kept_in(y, p->height)};
    p->was_down = down;
    if (released) {
        return let_go(p);
    }
    if (pressed && !p->by_window) {
        p->dragging = true, p->from = p->at;
    }
    return p->by_window || p->dragging ? PICKER_CHANGED : PICKER_SAME;
}

enum picker_outcome picker_key(struct picker *p, uint32_t keysym) {
    if (keysym == KEY_ESCAPE) {
        return PICKER_CANCELLED;
    }
    if (keysym != KEY_SPACE) {
        return PICKER_SAME;
    }
    p->by_window = !p->by_window, p->dragging = false, p->was_down = false; /* a button still held is let go for nothing */
    return PICKER_CHANGED;
}
