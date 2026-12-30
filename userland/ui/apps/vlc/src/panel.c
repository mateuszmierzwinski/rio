#include "panel.h"

#include "effects.h"
#include "look.h"
#include "slider.h"

#define TEXT_PX 13.0f
#define CLOSE_SIDE 18
#define CROSS 8 /* the close box's cross: its side */

bool panel_inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

struct canvas_rect panel_close_box(struct canvas_rect at) {
    return (struct canvas_rect){at.x + at.w - CLOSE_SIDE - 8, at.y + (PANEL_HEAD - CLOSE_SIDE) / 2, CLOSE_SIDE, CLOSE_SIDE};
}

void panel_text(struct canvas *to, const struct canvas_font *font, int32_t x, int32_t y, const char *text, canvas_color ink) {
    if (font != NULL) {
        (void)canvas_text(to, font, x, y, TEXT_PX, text, ink);
    }
}

void panel_text_centred(struct canvas *to, const struct canvas_font *font, int32_t x, int32_t y, const char *text,
                        canvas_color ink) {
    if (font != NULL) {
        panel_text(to, font, x - canvas_text_width(font, TEXT_PX, text) / 2, y, text, ink);
    }
}

/* The close box: a round field with a cross of two strokes. */
static void draw_close_box(struct canvas *to, struct canvas_rect box) {
    int32_t left = box.x + (box.w - CROSS) / 2, top = box.y + (box.h - CROSS) / 2;
    canvas_round_rect(to, box, box.w / 2, canvas_rgba(128, 128, 128, 110));
    for (int32_t i = 0; i < CROSS; i++) {
        canvas_fill_over(to, (struct canvas_rect){left + i, top + i, 2, 2}, look_ink());
        canvas_fill_over(to, (struct canvas_rect){left + CROSS - 1 - i, top + i, 2, 2}, look_ink());
    }
}

void panel_draw_plate(struct canvas *to, const struct canvas_font *font, struct canvas_rect at, const char *title) {
    canvas_round_rect(to, (struct canvas_rect){at.x - 1, at.y - 1, at.w + 2, at.h + 2}, 9, canvas_rgba(120, 135, 150, 160));
    canvas_round_rect(to, at, 8, look_dark() ? 0xff232c3bu : 0xfff6f8fau);
    panel_text(to, font, at.x + 14, at.y + 20, title, look_ink());
    draw_close_box(to, panel_close_box(at));
}

void panel_draw_button(struct canvas *to, const struct canvas_font *font, struct canvas_rect at, const char *label, bool on) {
    canvas_round_rect(to, at, 6, on ? SLIDER_ACCENT : canvas_rgba(128, 128, 128, 70));
    panel_text_centred(to, font, at.x + at.w / 2, at.y + at.h / 2 + 5, label, on ? canvas_rgba(255, 255, 255, 255) : look_ink());
}
