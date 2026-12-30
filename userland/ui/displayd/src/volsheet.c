#include "volsheet.h"

#include <stdio.h>

#include "effects.h"
#include "look.h"
#include "rects.h"

#define PAD 14
#define TRACK_Y 44
#define TRACK_H 4
#define KNOB 14
#define SLIDER_TOP 28
#define SLIDER_FOOT 60
#define LINK_TOP 64
#define GAP 8 /* between the sheet and the panel's foot, and the screen's edges */

static const struct canvas_rect track = {PAD, TRACK_Y, VOLSHEET_WIDTH - 2 * PAD, TRACK_H};

#define ACCENT 0xff2fc8b0u /* the slider's filled part: the teal the mixer's faders use */

struct canvas_rect volsheet_place(struct canvas_rect panel_at, struct canvas_rect screen) {
    struct canvas_rect at = {panel_at.x + panel_at.w - VOLSHEET_WIDTH, panel_at.y + panel_at.h - 44 - VOLSHEET_HEIGHT, VOLSHEET_WIDTH,
                             VOLSHEET_HEIGHT};
    (void)rect_moved_inside(at, rect_grow(screen, -GAP), &at); /* a screen smaller than the sheet leaves it where it was */
    return at;
}

enum volsheet_part volsheet_part_at(int32_t x, int32_t y) {
    if (x < 0 || x >= VOLSHEET_WIDTH || y < 0 || y >= VOLSHEET_HEIGHT) {
        return VOLSHEET_NOTHING;
    }
    if (y >= SLIDER_TOP && y < SLIDER_FOOT) {
        return VOLSHEET_SLIDER;
    }
    return y >= LINK_TOP ? VOLSHEET_LINK_ROW : VOLSHEET_NOTHING;
}

uint32_t volsheet_percent_at(int32_t x) {
    int32_t along = x - track.x;
    if (along <= 0) {
        return 0;
    }
    return along >= track.w ? 100u : (uint32_t)((along * 100 + track.w / 2) / track.w);
}

static void words(struct canvas *c, const struct canvas_font *font, int32_t x, int32_t y, const char *text, canvas_color ink) {
    if (font != NULL) {
        canvas_text(c, font, x, y, 12.5f, text, ink);
    }
}

void volsheet_draw(struct canvas *surface, const struct canvas_font *font, uint32_t percent, bool link_lit) {
    uint32_t shown = percent > 100u ? 100u : percent;
    int32_t filled = track.w * (int32_t)shown / 100;
    char number[8];
    snprintf(number, sizeof number, "%u%%", shown);
    canvas_fill(surface, (struct canvas_rect){0, 0, surface->width, surface->height}, look_glass(235));
    words(surface, font, PAD, 22, "Volume", look_ink());
    words(surface, font, VOLSHEET_WIDTH - PAD - 34, 22, number, look_grey());
    canvas_round_rect(surface, track, TRACK_H / 2, look_field(255));
    canvas_round_rect(surface, (struct canvas_rect){track.x, track.y, filled, track.h}, TRACK_H / 2, ACCENT);
    canvas_round_rect(surface, (struct canvas_rect){track.x + filled - KNOB / 2, TRACK_Y + TRACK_H / 2 - KNOB / 2, KNOB, KNOB}, KNOB / 2,
                      look_ink());
    words(surface, font, PAD, LINK_TOP + 18, VOLSHEET_LINK, link_lit ? ACCENT : look_grey());
}
