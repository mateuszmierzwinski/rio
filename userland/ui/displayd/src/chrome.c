#include "chrome.h"

#include "effects.h"

#define MARGIN 10

struct canvas_rect chrome_content(const struct canvas *surface) {
    return (struct canvas_rect){MARGIN, CHROME_TITLE_HEIGHT, surface->width - 2 * MARGIN,
                                surface->height - CHROME_TITLE_HEIGHT - MARGIN};
}

/* The three buttons at the title bar's left: close, minimise, zoom. */
static void buttons(struct canvas *s) {
    static const canvas_color color[3] = {0xffe5534bu, 0xffe5b53bu, 0xff4bbf5bu};
    for (int32_t i = 0; i < 3; i++) {
        canvas_round_rect(s, (struct canvas_rect){14 + i * 20, CHROME_TITLE_HEIGHT / 2 - 6, 12, 12}, 6, color[i]);
    }
}

/* A one-pixel light line round the edge: glass catches light on its rim. */
static void rim(struct canvas *s) {
    const canvas_color light = canvas_rgba(255, 255, 255, 90);
    canvas_fill_over(s, (struct canvas_rect){0, 0, s->width, 1}, light);
    canvas_fill_over(s, (struct canvas_rect){0, s->height - 1, s->width, 1}, light);
    canvas_fill_over(s, (struct canvas_rect){0, 1, 1, s->height - 2}, light);
    canvas_fill_over(s, (struct canvas_rect){s->width - 1, 1, 1, s->height - 2}, light);
}

#define TITLE_PX 15.0f

/* The title, centred, in the dark ink glass needs to be read on. */
static void title_text(struct canvas *s, const struct canvas_font *font, const char *title) {
    int32_t w = canvas_text_width(font, TITLE_PX, title);
    canvas_text(s, font, (s->width - w) / 2, CHROME_TITLE_HEIGHT / 2 + 5, TITLE_PX, title, 0xe0182030u);
}

void chrome_draw(struct canvas *surface, canvas_color accent, int32_t radius, const struct canvas_font *font,
                 const char *title) {
    struct canvas_rect content = chrome_content(surface);
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, 0);
    canvas_fill_over(surface, (struct canvas_rect){0, 0, surface->width, CHROME_TITLE_HEIGHT},
                     canvas_rgba(255, 255, 255, 36));
    canvas_round_rect(surface, content, 10, canvas_rgba(255, 255, 255, 64));
    if (font != NULL && title != NULL) {
        title_text(surface, font, title);
    } else {
        canvas_round_rect(surface, (struct canvas_rect){surface->width / 2 - 40, CHROME_TITLE_HEIGHT / 2 - 3, 80, 6},
                          3, accent);
    }
    buttons(surface);
    rim(surface);
    canvas_round_corners(surface, radius);
}

void chrome_frame(struct canvas *frame, int32_t radius, const struct canvas_font *font, const char *title) {
    canvas_fill(frame, (struct canvas_rect){0, 0, frame->width, frame->height}, 0);
    canvas_fill_over(frame, (struct canvas_rect){0, 0, frame->width, CHROME_TITLE_HEIGHT},
                     canvas_rgba(255, 255, 255, 36));
    if (font != NULL && title != NULL) {
        title_text(frame, font, title);
    }
    buttons(frame);
    rim(frame);
    canvas_round_corners(frame, radius);
}

#define CLOSE_BUTTON_X 14 /* the first of the three buttons chrome_frame draws */
#define BUTTON_SIDE 12

bool chrome_on_close(int32_t x, int32_t y) {
    return x >= CLOSE_BUTTON_X && x < CLOSE_BUTTON_X + BUTTON_SIDE && y >= CHROME_TITLE_HEIGHT / 2 - BUTTON_SIDE / 2 &&
           y < CHROME_TITLE_HEIGHT / 2 + BUTTON_SIDE / 2;
}

void chrome_refresh(struct scene *s, uint32_t id, const struct canvas_font *font, const char *title) {
    struct canvas *frame = scene_frame(s, id);
    if (frame != NULL) {
        chrome_frame(frame, s->radius, font, title);
        scene_window_changed(s, id, (struct canvas_rect){0, 0, frame->width, CHROME_TITLE_HEIGHT});
    }
}
