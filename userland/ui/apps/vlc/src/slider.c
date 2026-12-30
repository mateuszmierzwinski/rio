#include "slider.h"

#include "effects.h"

static float within_one(float share) {
    return share < 0.0f ? 0.0f : share > 1.0f ? 1.0f : share;
}

int32_t slider_knob(const struct slider *s, float value) {
    float span = s->most - s->least;
    float share = within_one(span > 0.0f ? (value - s->least) / span : 0.0f);
    return (int32_t)((s->upright ? 1.0f - share : share) * (float)s->length);
}

float slider_value_at(const struct slider *s, int32_t x, int32_t y) {
    int32_t along = s->upright ? s->y + s->length - y : x - s->x;
    float share = within_one(s->length > 0 ? (float)along / (float)s->length : 0.0f);
    return s->least + share * (s->most - s->least);
}

bool slider_holds(const struct slider *s, int32_t x, int32_t y) {
    int32_t along = s->upright ? y - s->y : x - s->x, across = s->upright ? x - s->x : y - s->y;
    return along >= -SLIDER_REACH && along < s->length + SLIDER_REACH && across >= -SLIDER_REACH && across <= SLIDER_REACH;
}

void slider_draw(struct canvas *to, const struct slider *s, float value, bool lit) {
    int32_t knob = slider_knob(s, value);
    int32_t knob_x = s->upright ? s->x : s->x + knob, knob_y = s->upright ? s->y + knob : s->y;
    struct canvas_rect line = s->upright ? (struct canvas_rect){s->x - 2, s->y, 5, s->length}
                                         : (struct canvas_rect){s->x, s->y - 2, s->length, 5};
    struct canvas_rect filled = s->upright ? (struct canvas_rect){s->x - 2, s->y + knob, 5, s->length - knob}
                                           : (struct canvas_rect){s->x, s->y - 2, knob, 5};
    canvas_round_rect(to, line, 2, SLIDER_TRACK);
    canvas_round_rect(to, filled, 2, SLIDER_ACCENT);
    canvas_round_rect(to, (struct canvas_rect){knob_x - 6, knob_y - 6, 13, 13}, 6, lit ? canvas_rgba(255, 255, 255, 255) : SLIDER_ACCENT);
    if (lit) {
        canvas_round_rect(to, (struct canvas_rect){knob_x - 4, knob_y - 4, 9, 9}, 4, SLIDER_ACCENT);
    }
}
