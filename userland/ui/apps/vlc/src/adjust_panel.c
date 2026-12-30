#include "adjust_panel.h"

#include "look.h"
#include "slider.h"

#define ROW 30        /* from one slider to the next */
#define FIRST_ROW 50  /* the first slider's line, from the panel's top */
#define SLIDER_X 118
#define SLIDER_LENGTH 200

static const char *const names[ADJUST_VALUES] = {"Brightness", "Contrast", "Saturation"};

static struct slider slider_of(const struct adjust_panel *p, int32_t which) {
    return (struct slider){.x = p->at.x + SLIDER_X, .y = p->at.y + FIRST_ROW + ROW * which, .length = SLIDER_LENGTH,
                           .least = -(float)ADJUST_MOST, .most = (float)ADJUST_MOST};
}

static struct canvas_rect reset_button(const struct adjust_panel *p) {
    return (struct canvas_rect){p->at.x + 14, p->at.y + ADJUST_PANEL_H - 32, 72, 22};
}

enum adjust_part adjust_panel_at(const struct adjust_panel *p, int32_t x, int32_t y, int32_t *which) {
    if (panel_inside(panel_close_box(p->at), x, y)) {
        return ADJUST_CLOSE;
    }
    if (panel_inside(reset_button(p), x, y)) {
        return ADJUST_RESET;
    }
    for (int32_t i = 0; i < ADJUST_VALUES; i++) {
        struct slider s = slider_of(p, i);
        if (slider_holds(&s, x, y)) {
            *which = i;
            return ADJUST_SLIDER;
        }
    }
    return ADJUST_NOTHING;
}

/* The held slider's value from where the pointer is. True when it changed. */
static bool drag(const struct adjust_panel *p, struct adjust *values, int32_t x, int32_t y) {
    struct slider s = slider_of(p, p->held);
    float asked = slider_value_at(&s, x, y);
    int32_t value = adjust_clamped((int32_t)(asked < 0.0f ? asked - 0.5f : asked + 0.5f));
    bool changed = value != values->value[p->held];
    values->value[p->held] = value;
    return changed;
}

/* A press: what it was on is done. True when the values changed. */
static bool press(struct adjust_panel *p, struct adjust *values, int32_t x, int32_t y) {
    int32_t which = PANEL_NOT_HELD;
    switch (adjust_panel_at(p, x, y, &which)) {
    case ADJUST_CLOSE:
        p->open = false;
        return false;
    case ADJUST_RESET:
        *values = (struct adjust){{0, 0, 0}};
        return true;
    case ADJUST_SLIDER:
        p->held = which;
        return drag(p, values, x, y);
    default:
        return false;
    }
}

struct panel_result adjust_panel_pointer(struct adjust_panel *p, struct adjust *values, int32_t x, int32_t y, bool pressed,
                                         bool held) {
    struct panel_result r = {0};
    if (!p->open) {
        return r;
    }
    p->held = held ? p->held : PANEL_NOT_HELD;
    r.taken = panel_inside(p->at, x, y) || p->held != PANEL_NOT_HELD;
    if (pressed && r.taken) {
        r.changed = press(p, values, x, y);
    } else if (p->held != PANEL_NOT_HELD) {
        r.changed = drag(p, values, x, y);
    }
    return r;
}

void adjust_panel_draw(struct canvas *to, const struct canvas_font *font, const struct adjust_panel *p,
                       const struct adjust *values) {
    if (!p->open) {
        return;
    }
    panel_draw_plate(to, font, p->at, "Adjust the picture");
    for (int32_t i = 0; i < ADJUST_VALUES; i++) {
        struct slider s = slider_of(p, i);
        panel_text(to, font, p->at.x + 14, s.y + 5, names[i], look_ink());
        slider_draw(to, &s, (float)values->value[i], p->held == i);
    }
    panel_draw_button(to, font, reset_button(p), "Reset", false);
}
