/* layout — see layout.h. */
#include "layout.h"

#include <stdio.h>

#define BODY_TOP (LAYOUT_TOP + LAYOUT_OPTIONS_H)
#define OPTION_W 196
#define OPTION_LABEL 92   /* an option's word and number, left of its slider */
#define LIST_TOP (BODY_TOP + 24) /* under the panel's "Layers" */
#define CONTROLS_H 168    /* the opacity, the blend mode and four rows of buttons */
#define EYE_W 22
#define OPACITY_LABEL 76
#define BUTTON_W 90
#define DIALOG_W 380
#define DIALOG_HEAD 44
#define DIALOG_ROW 38
#define DIALOG_FOOT 52
#define DIALOG_LABEL 150
#define DIALOG_BUTTON_W 96
#define NO_BOX ((struct canvas_rect){0, 0, 0, 0})

/* A kind of part: how many of it there are and where each stands. */
struct family {
    uint32_t (*count)(const struct layout *l);
    struct canvas_rect (*box)(const struct layout *l, uint32_t index);
};

static int32_t body_bottom(const struct layout *l) {
    return l->height - LAYOUT_STATUS_H - LAYOUT_COLOURS_H;
}

static int32_t panel_left(const struct layout *l) {
    return l->width - LAYOUT_RIGHT_W;
}

static int32_t controls_top(const struct layout *l) {
    return body_bottom(l) - CONTROLS_H;
}

static uint32_t one(const struct layout *l) {
    (void)l;
    return 1;
}

static uint32_t tools(const struct layout *l) {
    (void)l;
    return LAYOUT_TOOLS;
}

static uint32_t options(const struct layout *l) {
    (void)l;
    return LAYOUT_OPTIONS;
}

static uint32_t layers(const struct layout *l) {
    return l->layers;
}

static uint32_t buttons(const struct layout *l) {
    (void)l;
    return LAYOUT_LAYER_BUTTONS;
}

static uint32_t swatches(const struct layout *l) {
    (void)l;
    return LAYOUT_SWATCHES;
}

static struct canvas_rect tool_box(const struct layout *l, uint32_t index) {
    (void)l;
    return (struct canvas_rect){LAYOUT_PAD, BODY_TOP + 4 + (int32_t)index * LAYOUT_TOOL_H, LAYOUT_LEFT_W - 2 * LAYOUT_PAD,
                                LAYOUT_TOOL_H - 2};
}

static struct canvas_rect option_box(const struct layout *l, uint32_t index) {
    (void)l;
    return (struct canvas_rect){LAYOUT_PAD + (int32_t)index * OPTION_W, LAYOUT_TOP + 4, OPTION_W - 8, LAYOUT_OPTIONS_H - 8};
}

static struct canvas_rect filled_box(const struct layout *l, uint32_t index) {
    (void)l, (void)index;
    return (struct canvas_rect){LAYOUT_PAD + (int32_t)LAYOUT_OPTIONS * OPTION_W, LAYOUT_TOP + 4, 72, LAYOUT_OPTIONS_H - 8};
}

uint32_t layout_rows(const struct layout *l) {
    int32_t room = controls_top(l) - LIST_TOP;
    return room > 0 ? (uint32_t)(room / LAYOUT_ROW_H) : 0;
}

static struct canvas_rect layer_box(const struct layout *l, uint32_t index) {
    uint32_t row = l->layers - 1u - index;
    if (index >= l->layers || row < l->scroll || row - l->scroll >= layout_rows(l)) {
        return NO_BOX;
    }
    return (struct canvas_rect){panel_left(l) + LAYOUT_PAD, LIST_TOP + (int32_t)(row - l->scroll) * LAYOUT_ROW_H,
                                LAYOUT_RIGHT_W - 2 * LAYOUT_PAD, LAYOUT_ROW_H - 2};
}

static struct canvas_rect eye_box(const struct layout *l, uint32_t index) {
    struct canvas_rect row = layer_box(l, index);
    row.w = row.w > 0 ? EYE_W : 0;
    return row;
}

static struct canvas_rect opacity_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){panel_left(l) + LAYOUT_PAD, controls_top(l) + 4, LAYOUT_RIGHT_W - 2 * LAYOUT_PAD, 22};
}

static struct canvas_rect blend_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){panel_left(l) + LAYOUT_PAD, controls_top(l) + 32, LAYOUT_RIGHT_W - 2 * LAYOUT_PAD, 24};
}

static struct canvas_rect button_box(const struct layout *l, uint32_t index) {
    return (struct canvas_rect){panel_left(l) + LAYOUT_PAD + (int32_t)(index % 2u) * (BUTTON_W + 4),
                                controls_top(l) + 62 + (int32_t)(index / 2u) * 26, BUTTON_W, 22};
}

static struct canvas_rect foreground_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){LAYOUT_PAD, body_bottom(l) + 7, 30, 30};
}

static struct canvas_rect background_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){LAYOUT_PAD + 36, body_bottom(l) + 7, 30, 30};
}

static struct canvas_rect swap_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){LAYOUT_PAD + 74, body_bottom(l) + 9, 48, 26};
}

static struct canvas_rect swatch_box(const struct layout *l, uint32_t index) {
    return (struct canvas_rect){LAYOUT_PAD + 132 + (int32_t)index * 26, body_bottom(l) + 10, 24, 24};
}

static struct canvas_rect canvas_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){LAYOUT_LEFT_W, BODY_TOP, panel_left(l) - LAYOUT_LEFT_W, body_bottom(l) - BODY_TOP};
}

static struct canvas_rect panel_box(const struct layout *l, uint32_t index) {
    (void)index;
    return (struct canvas_rect){panel_left(l), BODY_TOP, LAYOUT_RIGHT_W, body_bottom(l) - BODY_TOP};
}

static const struct family families[PARTS] = {
    [PART_TOOL] = {tools, tool_box},
    [PART_OPTION] = {options, option_box},
    [PART_FILLED] = {one, filled_box},
    [PART_EYE] = {layers, eye_box},
    [PART_LAYER] = {layers, layer_box},
    [PART_LAYER_OPACITY] = {one, opacity_box},
    [PART_BLEND] = {one, blend_box},
    [PART_LAYER_BUTTON] = {buttons, button_box},
    [PART_FOREGROUND] = {one, foreground_box},
    [PART_BACKGROUND] = {one, background_box},
    [PART_SWAP] = {one, swap_box},
    [PART_SWATCH] = {swatches, swatch_box},
    [PART_CANVAS] = {one, canvas_box},
    [PART_LAYERS_PANEL] = {one, panel_box},
};

struct canvas_rect layout_box(const struct layout *l, enum layout_part part, uint32_t index) {
    if ((unsigned)part >= PARTS || families[part].box == NULL || index >= families[part].count(l)) {
        return NO_BOX;
    }
    return families[part].box(l, index);
}

struct canvas_rect layout_track(const struct layout *l, enum layout_part part, uint32_t index) {
    struct canvas_rect box = layout_box(l, part, index);
    int32_t label = part == PART_OPTION ? OPTION_LABEL : part == PART_LAYER_OPACITY ? OPACITY_LABEL : box.w;
    if (box.w <= label) {
        return NO_BOX;
    }
    return (struct canvas_rect){box.x + label, box.y + 2, box.w - label - 4, box.h - 4};
}

static bool holds(struct canvas_rect box, int32_t x, int32_t y) {
    return box.w > 0 && box.h > 0 && x >= box.x && y >= box.y && x < box.x + box.w && y < box.y + box.h;
}

struct layout_hit layout_hit_at(const struct layout *l, int32_t x, int32_t y) {
    for (unsigned part = PART_NOTHING + 1; part < PARTS; part++) {
        for (uint32_t index = 0; index < families[part].count(l); index++) {
            if (holds(families[part].box(l, index), x, y)) {
                return (struct layout_hit){(enum layout_part)part, index};
            }
        }
    }
    return (struct layout_hit){PART_NOTHING, 0};
}

uint32_t layout_scroll_to(const struct layout *l, uint32_t active) {
    uint32_t rows = layout_rows(l), row = active < l->layers ? l->layers - 1u - active : 0, scroll = l->scroll;
    uint32_t furthest = l->layers > rows ? l->layers - rows : 0;
    if (row < scroll) {
        scroll = row;
    } else if (rows != 0 && row >= scroll + rows) {
        scroll = row - rows + 1u;
    }
    return scroll > furthest ? furthest : scroll;
}

int32_t layout_slider_value(struct canvas_rect track, int32_t x, int32_t least, int32_t most) {
    int64_t span = track.w > 1 ? track.w - 1 : 1, along = (int64_t)x - track.x;
    along = along < 0 ? 0 : along > span ? span : along;
    return least + (int32_t)((along * ((int64_t)most - least) + span / 2) / span);
}

int32_t layout_slider_knob(struct canvas_rect track, int32_t value, int32_t least, int32_t most) {
    int64_t span = track.w > 1 ? track.w - 1 : 1;
    value = value < least ? least : value > most ? most : value;
    return most > least ? track.x + (int32_t)(((int64_t)value - least) * span / ((int64_t)most - least)) : track.x;
}

uint32_t layout_swatch(uint32_t index) {
    static const uint32_t colours[LAYOUT_SWATCHES] = {
        0xff000000u, 0xff404040u, 0xff808080u, 0xffc0c0c0u, 0xffffffffu, 0xff7a1f1fu, 0xffd62828u, 0xfff77f00u,
        0xfffcbf49u, 0xfffff3b0u, 0xff2d6a4fu, 0xff52b788u, 0xffb7e4c7u, 0xff0b3954u, 0xff1d7fd6u, 0xff8ecae6u,
        0xff3a0ca3u, 0xff7b2cbfu, 0xffc77dffu, 0xffb5179eu, 0xffff8fabu, 0xff6f4518u, 0xffbc8a5fu, 0xffe6ccb2u};
    return index < LAYOUT_SWATCHES ? colours[index] : 0xff000000u;
}

const char *layout_button_name(uint32_t button) {
    static const char *const names[LAYOUT_LAYER_BUTTONS] = {"Add", "Duplicate", "Delete", "Up", "Down", "Merge down", "Flatten"};
    return button < LAYOUT_LAYER_BUTTONS ? names[button] : "";
}

/* An option's word and its ends. */
static const struct {
    const char *name;
    int32_t least, most;
} option_ways[LAYOUT_OPTIONS] = {{"Size", 1, 200}, {"Hardness", 0, 100}, {"Opacity", 0, 100}, {"Tolerance", 0, 255}};

const char *layout_option_name(uint32_t option) {
    return option < LAYOUT_OPTIONS ? option_ways[option].name : "";
}

void layout_option_range(uint32_t option, int32_t *least, int32_t *most) {
    *least = option < LAYOUT_OPTIONS ? option_ways[option].least : 0;
    *most = option < LAYOUT_OPTIONS ? option_ways[option].most : 0;
}

struct canvas_rect layout_dialog(const struct layout *l, uint32_t sliders) {
    int32_t height = DIALOG_HEAD + (int32_t)(sliders > LAYOUT_DIALOG_SLIDERS ? LAYOUT_DIALOG_SLIDERS : sliders) * DIALOG_ROW + DIALOG_FOOT;
    return (struct canvas_rect){(l->width - DIALOG_W) / 2, LAYOUT_TOP + (l->height - LAYOUT_TOP - height) / 2, DIALOG_W, height};
}

/* A slider's whole row in the dialog: its word, its number and its track. */
static struct canvas_rect dialog_row(const struct layout *l, uint32_t sliders, uint32_t index) {
    struct canvas_rect box = layout_dialog(l, sliders);
    if (index >= sliders || index >= LAYOUT_DIALOG_SLIDERS) {
        return NO_BOX;
    }
    return (struct canvas_rect){box.x, box.y + DIALOG_HEAD + (int32_t)index * DIALOG_ROW, box.w, DIALOG_ROW};
}

struct canvas_rect layout_dialog_track(const struct layout *l, uint32_t sliders, uint32_t index) {
    struct canvas_rect row = dialog_row(l, sliders, index);
    if (row.w <= 0) {
        return NO_BOX;
    }
    return (struct canvas_rect){row.x + DIALOG_LABEL, row.y + 10, row.w - DIALOG_LABEL - 16, 18};
}

struct canvas_rect layout_dialog_button(const struct layout *l, uint32_t sliders, enum layout_dialog_part button) {
    struct canvas_rect box = layout_dialog(l, sliders);
    int32_t from_right = button == DIALOG_APPLY ? 2 * DIALOG_BUTTON_W + 24 : DIALOG_BUTTON_W + 16;
    if (button != DIALOG_APPLY && button != DIALOG_CANCEL) {
        return NO_BOX;
    }
    return (struct canvas_rect){box.x + box.w - from_right, box.y + box.h - 40, DIALOG_BUTTON_W, 28};
}

struct layout_dialog_hit layout_dialog_hit(const struct layout *l, uint32_t sliders, int32_t x, int32_t y) {
    if (!holds(layout_dialog(l, sliders), x, y)) {
        return (struct layout_dialog_hit){DIALOG_OUTSIDE, 0};
    }
    for (uint32_t index = 0; index < sliders; index++) {
        if (holds(dialog_row(l, sliders, index), x, y)) {
            return (struct layout_dialog_hit){DIALOG_SLIDER, index};
        }
    }
    for (unsigned button = DIALOG_APPLY; button <= DIALOG_CANCEL; button++) {
        if (holds(layout_dialog_button(l, sliders, (enum layout_dialog_part)button), x, y)) {
            return (struct layout_dialog_hit){(enum layout_dialog_part)button, 0};
        }
    }
    return (struct layout_dialog_hit){DIALOG_NOTHING, 0};
}

void layout_status_text(const struct layout_status *status, char *out) {
    char zoom[16];
    if (status->zoom % 10u == 0) {
        snprintf(zoom, sizeof zoom, "%u%%", status->zoom / 10u);
    } else {
        snprintf(zoom, sizeof zoom, "%u.%u%%", status->zoom / 10u, status->zoom % 10u);
    }
    snprintf(out, LAYOUT_STATUS, "%d x %d   %s   %s   %.31s   %.40s%s   %.60s", status->width, status->height, zoom,
             status->tool, status->layer, status->name[0] != '\0' ? status->name : "(not saved)",
             status->changed ? " (changed)" : "", status->note);
}

void layout_position_text(bool over, struct draw_point at, char *out) {
    out[0] = '\0';
    if (over) {
        snprintf(out, LAYOUT_POSITION, "%d, %d", at.x, at.y);
    }
}
