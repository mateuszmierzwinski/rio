#include "layout.h"

#include "controls.h"

static int32_t at_least(int32_t value, int32_t least) {
    return value < least ? least : value;
}

struct canvas_rect layout_content(struct canvas_rect film) {
    return (struct canvas_rect){0, 0, at_least(film.w, LAYOUT_LEAST_W) + 2 * LAYOUT_MARGIN,
                                LAYOUT_PICTURE_TOP + at_least(film.h, 2) + CONTROLS_BAR};
}

/* The room the picture may take. */
static struct canvas_rect picture_room(int32_t content_w, int32_t content_h, bool full_screen) {
    if (full_screen) {
        return (struct canvas_rect){0, 0, at_least(content_w, 2), at_least(content_h, 2)};
    }
    return (struct canvas_rect){LAYOUT_MARGIN, LAYOUT_PICTURE_TOP, at_least(content_w - 2 * LAYOUT_MARGIN, 2),
                                at_least(content_h - LAYOUT_PICTURE_TOP - CONTROLS_BAR, 2)};
}

struct layout layout_of(int32_t content_w, int32_t content_h, struct canvas_rect film, bool full_screen) {
    struct canvas_rect room = picture_room(content_w, content_h, full_screen);
    struct canvas_rect fit = controls_fit(film.w, film.h, room.w, room.h);
    return (struct layout){.picture = {room.x + (room.w - fit.w) / 2, room.y + (room.h - fit.h) / 2, fit.w, fit.h},
                           .bar_top = content_h - CONTROLS_BAR,
                           .chrome = !full_screen};
}

struct canvas_rect layout_panel(int32_t content_w, const struct layout *l, int32_t panel_w, int32_t panel_h) {
    int32_t top = l->chrome ? LAYOUT_PICTURE_TOP : 0;
    return (struct canvas_rect){at_least((content_w - panel_w) / 2, 0), top + at_least((l->bar_top - top - panel_h) / 2, 0),
                                panel_w, panel_h};
}
