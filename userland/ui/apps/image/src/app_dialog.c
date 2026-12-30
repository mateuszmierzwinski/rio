/* app_dialog — the image editor's dialogs of sliders (app.h): a new
 * picture's size, Scale image, Canvas size, the two colours, and the three
 * colour adjustments that have settings, which show on the picture while
 * the sliders move. Each kind says what its sliders are, what Apply and
 * Cancel do and what a moved slider does; the rest is the same for all. */
#include <string.h>

#include "app.h"
#include "transform.h"

#define BIG_STEP 10 /* an arrow key's step with Shift held */

/* What one kind of dialog is (NULL: nothing to do at that moment). */
struct dialog_way {
    const char *title;
    void (*begin)(void);  /* sets the sliders */
    void (*apply)(void);
    void (*cancel)(void);
    void (*moved)(void);  /* a slider's value changed */
};

/* What a key does in a dialog: moves the slider, moves to another slider, or presses a button. */
struct key_way {
    uint32_t keysym;
    int32_t value_step, focus_step;
    enum layout_dialog_part button;
};

static void set_sliders(const struct adjust_setting *setting, uint32_t count) {
    s.dialog.count = count > LAYOUT_DIALOG_SLIDERS ? LAYOUT_DIALOG_SLIDERS : count;
    for (uint32_t i = 0; i < s.dialog.count; i++) {
        s.dialog.setting[i] = setting[i];
        s.dialog.value[i] = setting[i].start;
    }
}

/* ── the kinds ─────────────────────────────────────────────────────────── */

static void begin_new(void) {
    static const struct adjust_setting sliders[] = {{"Width", 1, 4096, 800}, {"Height", 1, 4096, 600}};
    set_sliders(sliders, 2);
}

static void apply_new(void) {
    if (!app_start_blank(s.dialog.value[0], s.dialog.value[1])) {
        app_note("No memory for a picture of this size.");
    }
}

/* The sliders of a dialog that asks for a size: the picture's own to begin with, and a switch named `third`. */
static void begin_a_size(const char *third, int32_t third_start) {
    struct adjust_setting sliders[] = {{"Width", 1, DOC_SIDE_MAX, s.doc.width}, {"Height", 1, DOC_SIDE_MAX, s.doc.height},
                                       {third, 0, 1, third_start}};
    set_sliders(sliders, 3);
}

static void begin_scale(void) {
    begin_a_size("Smooth", 1);
}

static void apply_scale(void) {
    struct transform t = {.kind = TRANSFORM_SCALE, .width = s.dialog.value[0], .height = s.dialog.value[1],
                          .smooth = s.dialog.value[2] != 0};
    app_transform(&t);
}

static void begin_canvas_size(void) {
    begin_a_size("Centred", 0);
}

/* The picture given another size around what is there: from its top left corner, or with Centred from its middle. */
static void apply_canvas_size(void) {
    bool centred = s.dialog.value[2] != 0;
    struct transform t = {.kind = TRANSFORM_RESIZE, .width = s.dialog.value[0], .height = s.dialog.value[1],
                          .x = centred ? (s.dialog.value[0] - s.doc.width) / 2 : 0,
                          .y = centred ? (s.dialog.value[1] - s.doc.height) / 2 : 0};
    app_transform(&t);
}

/* The colour a colour dialog is for. */
static uint32_t *colour_asked(void) {
    return s.dialog.kind == DIALOG_BACKGROUND ? &s.background : &s.foreground;
}

static void begin_colour(void) {
    static const struct adjust_setting sliders[] = {{"Red", 0, 255, 0}, {"Green", 0, 255, 0}, {"Blue", 0, 255, 0}, {"Alpha", 0, 255, 255}};
    uint32_t colour = *colour_asked();
    set_sliders(sliders, 4);
    for (uint32_t i = 0; i < 3u; i++) {
        s.dialog.value[i] = (int32_t)((colour >> (16u - 8u * i)) & 0xffu);
    }
    s.dialog.value[3] = (int32_t)(colour >> 24);
}

uint32_t app_dialog_colour(void) {
    return (uint32_t)s.dialog.value[3] << 24 | (uint32_t)s.dialog.value[0] << 16 | (uint32_t)s.dialog.value[1] << 8 |
           (uint32_t)s.dialog.value[2];
}

static void apply_colour(void) {
    *colour_asked() = app_dialog_colour();
}

static void begin_adjust(void) {
    uint32_t count = 0;
    const struct adjust_setting *setting = adjust_settings(s.dialog.adjust, &count);
    set_sliders(setting, count);
    s.dialog.title = adjust_name(s.dialog.adjust);
    app_begin_change();
}

/* The adjustment as the sliders stand, shown on the layer from what it was before the dialog. */
static void show_adjust(void) {
    struct adjust a = {.kind = s.dialog.adjust, .value = {s.dialog.value[0], s.dialog.value[1], s.dialog.value[2]}};
    adjust_apply(s.doc.layer[s.doc.active].px, s.before, s.doc.width, &s.selection, app_selected_area(), &a);
    app_changed_pixels(app_selected_area());
}

static void apply_adjust(void) {
    app_keep_change(app_selected_area(), NULL);
}

static const struct dialog_way ways[DIALOG_KINDS] = {
    [DIALOG_NEW] = {"New picture", begin_new, apply_new, NULL, NULL},
    [DIALOG_SCALE] = {"Scale image", begin_scale, apply_scale, NULL, NULL},
    [DIALOG_CANVAS_SIZE] = {"Canvas size", begin_canvas_size, apply_canvas_size, NULL, NULL},
    [DIALOG_FOREGROUND] = {"Foreground colour", begin_colour, apply_colour, NULL, NULL},
    [DIALOG_BACKGROUND] = {"Background colour", begin_colour, apply_colour, NULL, NULL},
    [DIALOG_ADJUST] = {"", begin_adjust, apply_adjust, app_drop_change, show_adjust},
};

/* ── what is the same for all ──────────────────────────────────────────── */

void app_dialog_open(enum dialog_kind kind, uint32_t adjust) {
    if (kind <= DIALOG_CLOSED || kind >= DIALOG_KINDS) {
        return;
    }
    s.dialog = (struct dialog){.kind = kind, .title = ways[kind].title, .adjust = adjust};
    ways[kind].begin();
    ui_menu_close(&s.menu);
    s.stale = true;
}

/* The dialog shut by one of its buttons: what the button does is done first. */
static void shut_by(enum layout_dialog_part button) {
    void (*done)(void) = button == DIALOG_APPLY ? ways[s.dialog.kind].apply : ways[s.dialog.kind].cancel;
    if (done != NULL) {
        done();
    }
    s.dialog.kind = DIALOG_CLOSED;
    s.stale = true;
}

/* A slider given a value, brought between its ends; the kind is told when that changed it. */
static void set_value(uint32_t index, int32_t value) {
    const struct adjust_setting *setting = &s.dialog.setting[index];
    value = value < setting->least ? setting->least : value > setting->most ? setting->most : value;
    if (value == s.dialog.value[index]) {
        return;
    }
    s.dialog.value[index] = value;
    if (ways[s.dialog.kind].moved != NULL) {
        ways[s.dialog.kind].moved();
    }
    s.stale = true;
}

/* The slider in use set from where the pointer is along its track. */
static void slide_to(int32_t x) {
    struct layout l = app_layout();
    const struct adjust_setting *setting = &s.dialog.setting[s.dialog.focus];
    struct canvas_rect track = layout_dialog_track(&l, s.dialog.count, s.dialog.focus);
    set_value(s.dialog.focus, layout_slider_value(track, x, setting->least, setting->most));
}

static void press(struct layout_dialog_hit hit, int32_t x) {
    if (hit.part == DIALOG_SLIDER) {
        s.dialog.focus = hit.index;
        s.dialog.sliding = true;
        s.stale = true;
        slide_to(x);
    } else if (hit.part == DIALOG_APPLY || hit.part == DIALOG_CANCEL) {
        shut_by(hit.part);
    }
}

void app_dialog_pointer(const struct window_event *ev, uint32_t fresh) {
    struct layout l = app_layout();
    if ((fresh & 1u) != 0) {
        press(layout_dialog_hit(&l, s.dialog.count, ev->x, ev->y), ev->x);
    } else if ((ev->buttons & 1u) != 0 && s.dialog.sliding) {
        slide_to(ev->x);
    } else if ((ev->buttons & 1u) == 0) {
        s.dialog.sliding = false;
    }
}

static const struct key_way key_ways[] = {
    {KEY_LEFT, -1, 0, DIALOG_NOTHING},  {KEY_RIGHT, 1, 0, DIALOG_NOTHING},  {KEY_UP, 0, -1, DIALOG_NOTHING},
    {KEY_DOWN, 0, 1, DIALOG_NOTHING},   {KEY_TAB, 0, 1, DIALOG_NOTHING},    {KEY_RETURN, 0, 0, DIALOG_APPLY},
    {KEY_ESCAPE, 0, 0, DIALOG_CANCEL},
};

/* A key's way carried out on the dialog. */
static void follow(const struct key_way *way) {
    if (way->button != DIALOG_NOTHING) {
        shut_by(way->button);
        return;
    }
    if (s.dialog.count == 0) {
        return;
    }
    s.dialog.focus = (uint32_t)((int32_t)(s.dialog.focus + s.dialog.count) + way->focus_step) % s.dialog.count;
    set_value(s.dialog.focus, s.dialog.value[s.dialog.focus] + way->value_step * (s.shift ? BIG_STEP : 1));
    s.stale = true;
}

void app_dialog_key(uint32_t keysym) {
    for (size_t i = 0; i < sizeof key_ways / sizeof key_ways[0]; i++) {
        if (key_ways[i].keysym == keysym) {
            follow(&key_ways[i]);
            return;
        }
    }
}
