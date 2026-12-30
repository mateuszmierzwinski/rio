#include "eq_panel.h"

#include <stdio.h>

#include "effects.h"
#include "look.h"
#include "slider.h"

#define ROW_TOP 34        /* the switch and the chooser, from the panel's top */
#define ROW_HEIGHT 24
#define BODY_TOP 66       /* the sliders, or the presets' names */
#define BODY_LEFT 14
#define COLUMN 40         /* from one slider to the next */
#define SLIDER_TOP 10     /* a slider's top, from the body's */
#define SLIDER_LENGTH 118
#define LABEL_BELOW 20    /* a slider's name: its baseline under the line's end */
#define NAME_COLUMNS 3u
#define NAME_W 146
#define NAME_H 24

void eq_band_label(char out[EQ_LABEL], float hz) {
    unsigned whole = hz > 0.0f && hz < 99000.0f ? (unsigned)(hz + 0.5f) : 0u;
    if (whole >= 1000u) {
        snprintf(out, EQ_LABEL, "%uk", (whole + 500u) / 1000u);
    } else {
        snprintf(out, EQ_LABEL, "%u", whole);
    }
}

void eq_use_preset(struct eq *e, const struct eq_facts *f, uint32_t index) {
    if (index >= f->presets) {
        return;
    }
    e->preset = (int32_t)index;
    e->preamp = f->preset[index].preamp;
    for (uint32_t i = 0; i < EQ_BANDS; i++) {
        e->amp[i] = f->preset[index].amp[i];
    }
}

static struct canvas_rect switch_button(const struct eq_panel *p) {
    return (struct canvas_rect){p->at.x + BODY_LEFT, p->at.y + ROW_TOP, 64, ROW_HEIGHT};
}

static struct canvas_rect chooser_button(const struct eq_panel *p) {
    return (struct canvas_rect){p->at.x + BODY_LEFT + 76, p->at.y + ROW_TOP, 220, ROW_HEIGHT};
}

static struct slider slider_of(const struct eq_panel *p, int32_t index) {
    return (struct slider){.x = p->at.x + BODY_LEFT + COLUMN * index + COLUMN / 2, .y = p->at.y + BODY_TOP + SLIDER_TOP,
                           .length = SLIDER_LENGTH, .upright = true, .least = -EQ_REACH_DB, .most = EQ_REACH_DB};
}

/* Where preset `index`'s name stands in the list: down the first column, then the next. */
static struct canvas_rect name_cell(const struct eq_panel *p, uint32_t index) {
    uint32_t rows = EQ_PRESETS / NAME_COLUMNS;
    return (struct canvas_rect){p->at.x + BODY_LEFT + NAME_W * (int32_t)(index / rows),
                                p->at.y + BODY_TOP + 6 + NAME_H * (int32_t)(index % rows), NAME_W, NAME_H};
}

/* The preset whose name is at (x, y) of the list, or EQ_OWN. */
static int32_t name_at(const struct eq_panel *p, const struct eq_facts *f, int32_t x, int32_t y) {
    for (uint32_t i = 0; i < f->presets; i++) {
        if (panel_inside(name_cell(p, i), x, y)) {
            return (int32_t)i;
        }
    }
    return EQ_OWN;
}

/* The slider at (x, y), or PANEL_NOT_HELD. */
static int32_t slider_at(const struct eq_panel *p, const struct eq_facts *f, int32_t x, int32_t y) {
    for (int32_t i = 0; i <= (int32_t)f->bands; i++) {
        struct slider s = slider_of(p, i);
        if (slider_holds(&s, x, y)) {
            return i;
        }
    }
    return PANEL_NOT_HELD;
}

enum eq_part eq_panel_at(const struct eq_panel *p, const struct eq_facts *f, int32_t x, int32_t y, int32_t *index) {
    if (panel_inside(panel_close_box(p->at), x, y)) {
        return EQ_CLOSE;
    }
    if (panel_inside(switch_button(p), x, y)) {
        return EQ_SWITCH;
    }
    if (panel_inside(chooser_button(p), x, y)) {
        return EQ_CHOOSER;
    }
    *index = p->choosing ? name_at(p, f, x, y) : slider_at(p, f, x, y);
    if (*index < 0) {
        return EQ_NOTHING;
    }
    return p->choosing ? EQ_PRESET : EQ_SLIDER;
}

static float *slider_value(struct eq *e, int32_t index) {
    return index == EQ_PREAMP ? &e->preamp : &e->amp[index - 1];
}

/* The held slider's value from where the pointer is: the shape is the person's own from here, and on. */
static void drag(const struct eq_panel *p, struct eq *e, int32_t x, int32_t y) {
    struct slider s = slider_of(p, p->held);
    *slider_value(e, p->held) = slider_value_at(&s, x, y);
    e->preset = EQ_OWN;
    e->on = true;
}

/* A press: what it was on is done. True when the sound's shape changed. */
static bool press(struct eq_panel *p, const struct eq_facts *f, struct eq *e, int32_t x, int32_t y) {
    int32_t index = PANEL_NOT_HELD;
    switch (eq_panel_at(p, f, x, y, &index)) {
    case EQ_CLOSE:
        p->open = p->choosing = false;
        return false;
    case EQ_SWITCH:
        e->on = !e->on;
        return true;
    case EQ_CHOOSER:
        p->choosing = !p->choosing;
        return false;
    case EQ_PRESET:
        eq_use_preset(e, f, (uint32_t)index);
        e->on = true, p->choosing = false;
        return true;
    case EQ_SLIDER:
        p->held = index;
        drag(p, e, x, y);
        return true;
    default:
        return false;
    }
}

struct panel_result eq_panel_pointer(struct eq_panel *p, const struct eq_facts *f, struct eq *e, int32_t x, int32_t y,
                                     bool pressed, bool held) {
    struct panel_result r = {0};
    if (!p->open) {
        return r;
    }
    p->held = held ? p->held : PANEL_NOT_HELD;
    r.taken = panel_inside(p->at, x, y) || p->held != PANEL_NOT_HELD;
    if (pressed && r.taken) {
        r.changed = press(p, f, e, x, y);
    } else if (p->held != PANEL_NOT_HELD) {
        drag(p, e, x, y);
        r.changed = true;
    }
    return r;
}

/* The presets' names, the one in use marked. */
static void draw_names(struct canvas *to, const struct canvas_font *font, const struct eq_panel *p, const struct eq_facts *f,
                       const struct eq *e) {
    for (uint32_t i = 0; i < f->presets; i++) {
        struct canvas_rect cell = name_cell(p, i);
        bool used = e->preset == (int32_t)i;
        if (used) {
            canvas_round_rect(to, (struct canvas_rect){cell.x, cell.y + 1, cell.w - 4, cell.h - 2}, 5, SLIDER_ACCENT);
        }
        panel_text(to, font, cell.x + 8, cell.y + 17, f->preset[i].name, used ? canvas_rgba(255, 255, 255, 255) : look_ink());
    }
}

/* The preamp's and the bands' sliders with their names, and a hairline where 0 dB is. */
static void draw_sliders(struct canvas *to, const struct canvas_font *font, const struct eq_panel *p, const struct eq_facts *f,
                         const struct eq *e) {
    char label[EQ_LABEL];
    canvas_fill_over(to, (struct canvas_rect){p->at.x + BODY_LEFT, p->at.y + BODY_TOP + SLIDER_TOP + SLIDER_LENGTH / 2,
                                              COLUMN * ((int32_t)f->bands + 1), 1}, canvas_rgba(120, 135, 150, 110));
    for (int32_t i = 0; i <= (int32_t)f->bands; i++) {
        struct slider s = slider_of(p, i);
        float value = i == EQ_PREAMP ? e->preamp : e->amp[i - 1];
        eq_band_label(label, i == EQ_PREAMP ? 0.0f : f->hz[i - 1]);
        slider_draw(to, &s, value, p->held == i);
        panel_text_centred(to, font, s.x, s.y + s.length + LABEL_BELOW, i == EQ_PREAMP ? "Pre" : label, look_grey());
    }
}

void eq_panel_draw(struct canvas *to, const struct canvas_font *font, const struct eq_panel *p, const struct eq_facts *f,
                   const struct eq *e) {
    const char *preset = e->preset >= 0 && (uint32_t)e->preset < f->presets ? f->preset[e->preset].name : "Custom";
    if (!p->open) {
        return;
    }
    panel_draw_plate(to, font, p->at, "Equalizer");
    panel_draw_button(to, font, switch_button(p), e->on ? "On" : "Off", e->on);
    panel_draw_button(to, font, chooser_button(p), preset, p->choosing);
    if (p->choosing) {
        draw_names(to, font, p, f, e);
    } else {
        draw_sliders(to, font, p, f, e);
    }
}
