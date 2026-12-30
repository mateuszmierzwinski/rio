/* app_draw — the image editor's window drawn (app.h): the options' bar, the
 * tools, the picture, the layers, the colours, the status line, and over
 * them the menu, the right-click menu and the dialog. Where each thing
 * stands is layout.h's; the picture itself is zoom.h's. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "effects.h"
#include "look.h"

#define BASELINE 16 /* a line of words in a box 22 high: where its baseline is from the box's top */

static canvas_color accent(void) {
    return canvas_rgba(58, 134, 255, 255);
}

/* A straight colour as the canvas wants it. */
static canvas_color solid(uint32_t straight) {
    return canvas_rgba((uint8_t)(straight >> 16), (uint8_t)(straight >> 8), (uint8_t)straight, (uint8_t)(straight >> 24));
}

static void words(int32_t x, int32_t y, const char *text, canvas_color colour) {
    (void)canvas_text(&s.win.canvas, &s.font, x, y, APP_TEXT, text, colour);
}

/* A box with its word in the middle (NULL: none): lit when it is the one chosen. */
static void draw_plate(struct canvas_rect box, const char *label, bool lit) {
    if (box.w <= 0) {
        return;
    }
    canvas_round_rect(&s.win.canvas, box, 6, lit ? accent() : look_field(200));
    if (label != NULL) {
        words(box.x + (box.w - canvas_text_width(&s.font, APP_TEXT, label)) / 2, box.y + box.h / 2 + 5, label,
              lit ? APP_WHITE : look_ink());
    }
}

/* A slider: its groove along the track and its knob where the value is. */
static void draw_slider(struct canvas_rect track, const struct adjust_setting *setting, int32_t value) {
    int32_t knob = layout_slider_knob(track, value, setting->least, setting->most);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){track.x, track.y + track.h / 2 - 2, track.w, 4}, 2, look_field(230));
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){track.x, track.y + track.h / 2 - 2, knob - track.x, 4}, 2, accent());
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){knob - 6, track.y + track.h / 2 - 7, 13, 14}, 6, accent());
}

/* A slider with its word and its number left of it, in a box. */
static void draw_named_slider(struct canvas_rect box, struct canvas_rect track, const struct adjust_setting *setting, int32_t value) {
    char label[48];
    snprintf(label, sizeof label, "%s %d", setting->label, value);
    words(box.x + 2, box.y + BASELINE + (box.h - 22) / 2, label, look_ink());
    draw_slider(track, setting, value);
}

/* The bar under the menu: the four options of the tools as sliders, and the Filled switch. */
static void draw_the_options(const struct layout *l) {
    for (uint32_t i = 0; i < LAYOUT_OPTIONS; i++) {
        struct adjust_setting setting = {.label = layout_option_name(i)};
        layout_option_range(i, &setting.least, &setting.most);
        draw_named_slider(layout_box(l, PART_OPTION, i), layout_track(l, PART_OPTION, i), &setting, s.option[i]);
    }
    draw_plate(layout_box(l, PART_FILLED, 0), "Filled", s.filled);
}

static void draw_the_tools(const struct layout *l) {
    for (uint32_t tool = 0; tool < TOOLS; tool++) {
        draw_plate(layout_box(l, PART_TOOL, tool), command_tool_name(tool), tool == s.tool);
    }
}

/* A layer's row in the list: its eye (a dot while it is seen, a ring while it is not) and its name. */
static void draw_a_layer(const struct layout *l, uint32_t index) {
    struct canvas_rect row = layout_box(l, PART_LAYER, index), eye = layout_box(l, PART_EYE, index);
    bool active = index == s.doc.active;
    canvas_color ink = active ? APP_WHITE : look_ink();
    char name[24];
    snprintf(name, sizeof name, "%.23s", s.doc.layer[index].name);
    if (row.w <= 0) {
        return;
    }
    draw_plate(row, NULL, active);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){eye.x + 6, eye.y + 6, 10, 10}, 5, ink);
    if (!s.doc.layer[index].visible) {
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){eye.x + 8, eye.y + 8, 6, 6}, 3, active ? accent() : look_field(255));
    }
    words(eye.x + eye.w + 6, row.y + BASELINE, name, ink);
}

/* The right side: the layers top first, then the active one's opacity and blend mode, then the buttons. */
static void draw_the_layers(const struct layout *l) {
    struct canvas_rect panel = layout_box(l, PART_LAYERS_PANEL, 0);
    const struct layer *active = &s.doc.layer[s.doc.active];
    struct adjust_setting opacity = {"Opacity", 0, (int32_t)LAYER_OPAQUE, 0};
    char mode[48];
    words(panel.x + LAYOUT_PAD, panel.y + BASELINE + 2, "Layers", look_grey());
    for (uint32_t i = 0; i < s.doc.count; i++) {
        draw_a_layer(l, i);
    }
    draw_named_slider(layout_box(l, PART_LAYER_OPACITY, 0), layout_track(l, PART_LAYER_OPACITY, 0), &opacity, (int32_t)active->opacity);
    snprintf(mode, sizeof mode, "Mode: %s", layer_blend_name(active->blend));
    draw_plate(layout_box(l, PART_BLEND, 0), mode, false);
    for (uint32_t i = 0; i < LAYOUT_LAYER_BUTTONS; i++) {
        draw_plate(layout_box(l, PART_LAYER_BUTTON, i), layout_button_name(i), false);
    }
}

/* A colour in a thin grey frame, over white so that a see-through one shows pale. */
static void draw_a_colour(struct canvas_rect box, uint32_t straight) {
    struct canvas_rect inside = {box.x + 1, box.y + 1, box.w - 2, box.h - 2};
    canvas_fill(&s.win.canvas, box, canvas_rgba(110, 116, 128, 255));
    canvas_fill(&s.win.canvas, inside, APP_WHITE);
    canvas_fill_over(&s.win.canvas, inside, solid(straight));
}

/* The row under the picture: the foreground and background colours, Swap, the palette. */
static void draw_the_colours(const struct layout *l) {
    draw_a_colour(layout_box(l, PART_BACKGROUND, 0), s.background);
    draw_a_colour(layout_box(l, PART_FOREGROUND, 0), s.foreground);
    draw_plate(layout_box(l, PART_SWAP, 0), "Swap", false);
    for (uint32_t i = 0; i < LAYOUT_SWATCHES; i++) {
        draw_a_colour(layout_box(l, PART_SWATCH, i), layout_swatch(i));
    }
}

/* The status line: the picture, the zoom, the tool, the layer, the file and the note at the left; the pointer's place at the right. */
static void draw_the_status(void) {
    struct canvas_rect box = {0, s.win.canvas.height - LAYOUT_STATUS_H, s.win.canvas.width, LAYOUT_STATUS_H};
    struct layout_status status = {.width = s.doc.width, .height = s.doc.height, .zoom = s.view.zoom,
                                   .tool = command_tool_name(s.tool), .layer = s.doc.layer[s.doc.active].name,
                                   .name = app_leaf(s.path), .changed = s.changed, .note = s.note};
    char line[LAYOUT_STATUS], where[LAYOUT_POSITION];
    layout_status_text(&status, line);
    layout_position_text(s.over, s.pointer, where);
    canvas_fill(&s.win.canvas, box, UI_PAPER);
    words(LAYOUT_PAD, box.y + BASELINE - 1, line, look_ink());
    words(box.w - LAYOUT_PAD - canvas_text_width(&s.font, APP_TEXT, where), box.y + BASELINE - 1, where, look_grey());
    ui_damage(&s.ui, &s.win, box);
    s.status_stale = false;
}

/* The part of the picture's space inside `clip` drawn from the composite. */
static void draw_the_picture(struct canvas_rect clip) {
    struct zoom_scene scene = {s.view, app_space(), s.flat, &s.selection, look_field(70)};
    if (!zoom_draw(&s.win.canvas, &scene, clip)) {
        app_note("No memory to draw the picture with.");
    }
}

/* One of the dialog's sliders: its word and number, lit when the arrow keys move it, and its track. */
static void draw_a_dialog_slider(const struct layout *l, uint32_t index) {
    struct canvas_rect track = layout_dialog_track(l, s.dialog.count, index);
    char label[48];
    snprintf(label, sizeof label, "%s %d", s.dialog.setting[index].label, s.dialog.value[index]);
    words(layout_dialog(l, s.dialog.count).x + 16, track.y + 14, label, index == s.dialog.focus ? accent() : look_ink());
    draw_slider(track, &s.dialog.setting[index], s.dialog.value[index]);
}

/* The dialog over the window: its name, its sliders, a patch of the colour for the colours' dialogs, Apply and Cancel. */
static void draw_the_dialog(const struct layout *l) {
    struct canvas_rect box = layout_dialog(l, s.dialog.count);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){box.x - 1, box.y - 1, box.w + 2, box.h + 2}, 11, canvas_rgba(90, 96, 110, 255));
    canvas_round_rect(&s.win.canvas, box, 10, look_dark() ? canvas_rgba(40, 44, 52, 255) : canvas_rgba(244, 246, 250, 255));
    words(box.x + 16, box.y + 26, s.dialog.title, look_ink());
    for (uint32_t i = 0; i < s.dialog.count; i++) {
        draw_a_dialog_slider(l, i);
    }
    if (s.dialog.kind == DIALOG_FOREGROUND || s.dialog.kind == DIALOG_BACKGROUND) {
        draw_a_colour((struct canvas_rect){box.x + box.w - 56, box.y + 8, 40, 28}, app_dialog_colour());
    }
    draw_plate(layout_dialog_button(l, s.dialog.count, DIALOG_APPLY), "Apply", true);
    draw_plate(layout_dialog_button(l, s.dialog.count, DIALOG_CANCEL), "Cancel", false);
}

/* What lies over the window's content, last: the menu bar and its open list, the right-click menu, the dialog. */
static void draw_what_is_over(const struct layout *l) {
    ui_menu_draw(&s.menu, &s.win.canvas);
    if (s.popup.open) {
        ui_popup_draw(&s.popup, &s.win.canvas);
    }
    if (s.dialog.kind != DIALOG_CLOSED) {
        draw_the_dialog(l);
    }
}

static void draw_everything(void) {
    struct layout l = app_layout();
    struct canvas_rect content = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height - UI_CONTENT_TOP};
    canvas_fill(&s.win.canvas, content, UI_PAPER);
    draw_the_options(&l);
    draw_the_tools(&l);
    draw_the_picture(app_space());
    draw_the_layers(&l);
    draw_the_colours(&l);
    draw_the_status();
    draw_what_is_over(&l);
    ui_damage(&s.ui, &s.win, content);
}

/* Whether something lies over the picture, so that a part of it cannot be drawn alone. */
static bool is_covered(void) {
    return ui_menu_is_open(&s.menu) || s.popup.open || s.dialog.kind != DIALOG_CLOSED;
}

void app_draw(void) {
    struct canvas_rect part = zoom_to_window(&s.view, app_space(), s.show);
    doc_composite(&s.doc, s.recompose, s.flat);
    if (s.stale || (s.show.w > 0 && is_covered())) {
        draw_everything();
    } else if (part.w > 0) {
        draw_the_picture(part);
        ui_damage(&s.ui, &s.win, part);
    }
    if (s.status_stale) {
        draw_the_status();
    }
    s.stale = false;
    s.recompose = s.show = (struct canvas_rect){0, 0, 0, 0};
}
