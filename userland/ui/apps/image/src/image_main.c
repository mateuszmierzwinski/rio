/* rio-image — Image Editor (plan E5.3: "An image editor in the manner of
 * GIMP, on the native toolkit": layers, selections and the usual tools on a
 * picture, opened and saved in common formats). RIO's own program.
 *
 * A picture of layers, each with its opacity and blend mode, worked on with
 * selecting, painting and filling tools that act inside the selection;
 * turned, scaled and cropped; its colours adjusted; every step taken back
 * and forward again. Opened from the editor's own .rimg (every layer), PNG
 * and JPEG; saved as .rimg or as PNG with its alpha.
 *
 *   rio-image [picture]
 *
 * This file takes the events. The rest of the window is in the app_*.c files
 * (app.h says which does what); everything worked out with no window is in
 * the modules app.h names, tested on the host. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"

#define WHEEL_UP 8u /* the pointer's wheel, as buttons 4 and 5 */
#define WHEEL_DOWN 16u
#define RIGHT_BUTTON 4u
#define PAN_STEP 48 /* window pixels an arrow key moves the picture */
#define START_PICTURE_W 800
#define START_PICTURE_H 600

_Static_assert(LAYOUT_TOP == UI_CONTENT_TOP + UI_MENU_HEIGHT, "the layout begins under the menu bar");
_Static_assert(LAYOUT_TOOLS == TOOLS, "the layout has a box for every tool");

struct app s = {.tool = TOOL_BRUSH, .option = {12, 80, 100, 32}, .foreground = APP_BLACK, .background = APP_WHITE};

#define LINE {NULL, 0, false}
static struct ui_menu_item file_items[] = {{"New...", COMMAND_NEW, false},         {"Open...", COMMAND_OPEN, false},
                                           {"Save", COMMAND_SAVE, false},          {"Save as...", COMMAND_SAVE_AS, false},
                                           {"Export PNG...", COMMAND_EXPORT_PNG, false}, LINE,
                                           {"Close", COMMAND_CLOSE, false}};
static struct ui_menu_item edit_items[] = {{"Undo", COMMAND_UNDO, false},   {"Redo", COMMAND_REDO, false},   LINE,
                                           {"Cut", COMMAND_CUT, false},     {"Copy", COMMAND_COPY, false},   {"Paste", COMMAND_PASTE, false},
                                           {"Delete", COMMAND_CLEAR, false}, {"Fill with foreground", COMMAND_FILL, false}};
static struct ui_menu_item select_items[] = {{"All", COMMAND_SELECT_ALL, false}, {"None", COMMAND_SELECT_NONE, false},
                                             {"Invert", COMMAND_SELECT_INVERT, false}};
static struct ui_menu_item layer_items[] = {{"New layer", COMMAND_LAYER_ADD, false},   {"Duplicate", COMMAND_LAYER_DUPLICATE, false},
                                            {"Delete", COMMAND_LAYER_DELETE, false},   LINE,
                                            {"Raise", COMMAND_LAYER_RAISE, false},     {"Lower", COMMAND_LAYER_LOWER, false},
                                            LINE,                                      {"Merge down", COMMAND_LAYER_MERGE, false},
                                            {"Flatten image", COMMAND_LAYER_FLATTEN, false}, LINE,
                                            {"Show or hide", COMMAND_LAYER_SHOW, false}};
static struct ui_menu_item image_items[] = {{"Scale image...", COMMAND_SCALE, false},        {"Canvas size...", COMMAND_CANVAS_SIZE, false},
                                            {"Crop to selection", COMMAND_CROP, false},      LINE,
                                            {"Rotate 90 right", COMMAND_TURN_RIGHT, false},  {"Rotate 90 left", COMMAND_TURN_LEFT, false},
                                            {"Rotate 180", COMMAND_TURN_HALF, false},        LINE,
                                            {"Flip horizontal", COMMAND_FLIP_SIDEWAYS, false}, {"Flip vertical", COMMAND_FLIP_UPSIDE_DOWN, false}};
static struct ui_menu_item colour_items[] = {{"Brightness and contrast...", COMMAND_BRIGHTNESS, false},
                                             {"Hue and saturation...", COMMAND_HUE, false},
                                             {"Levels...", COMMAND_LEVELS, false},
                                             LINE,
                                             {"Invert", COMMAND_INVERT, false},
                                             {"Desaturate", COMMAND_DESATURATE, false}};
static struct ui_menu_item view_items[] = {{"Zoom in", COMMAND_ZOOM_IN, false}, {"Zoom out", COMMAND_ZOOM_OUT, false},
                                           {"Actual size", COMMAND_ZOOM_ACTUAL, false}, {"Fit", COMMAND_ZOOM_FIT, false}};
#define ITEMS(list) list, sizeof list / sizeof list[0]
static struct ui_menu_title titles[] = {{"File", ITEMS(file_items)},     {"Edit", ITEMS(edit_items)},   {"Select", ITEMS(select_items)},
                                        {"Layer", ITEMS(layer_items)},   {"Image", ITEMS(image_items)}, {"Colours", ITEMS(colour_items)},
                                        {"View", ITEMS(view_items)}};

/* The right-click menu on the picture. */
static const struct ui_popup_item popup_items[] = {
    {"Cut", COMMAND_CUT, false, NULL, 0},           {"Copy", COMMAND_COPY, false, NULL, 0},
    {"Paste", COMMAND_PASTE, false, NULL, 0},       {"Delete", COMMAND_CLEAR, false, NULL, 0},
    {NULL, 0, false, NULL, 0},                      {"Select all", COMMAND_SELECT_ALL, false, NULL, 0},
    {"Select none", COMMAND_SELECT_NONE, false, NULL, 0}, {"Invert selection", COMMAND_SELECT_INVERT, false, NULL, 0}};

/* ── the commands ──────────────────────────────────────────────────────── */

static void close_the_window(void) {
    s.closing = true;
}

/* What does each of File's commands that is not a dialog. */
static app_command *const file_ways[COMMANDS] = {[COMMAND_OPEN] = app_open, [COMMAND_SAVE] = app_save, [COMMAND_SAVE_AS] = app_save_as,
                                                 [COMMAND_EXPORT_PNG] = app_export_png, [COMMAND_CLOSE] = close_the_window};

void app_run(uint32_t command) {
    app_command *way = app_edit_command(command);
    s.note[0] = '\0';
    ui_menu_close(&s.menu);
    ui_popup_close(&s.popup);
    if (way == NULL && command < COMMANDS) {
        way = file_ways[command];
    }
    if (command >= COMMAND_TOOL && command < COMMAND_TOOL + TOOLS) {
        s.tool = command - COMMAND_TOOL;
    } else if (way != NULL) {
        way();
    }
    s.stale = true;
}

/* ── presses on the window's parts ─────────────────────────────────────── */

/* The slider being dragged set from where the pointer is along its track: one of the options, or the active layer's opacity. */
static void slide_to(int32_t x) {
    struct layout l = app_layout();
    struct canvas_rect track = layout_track(&l, s.slid, s.slid_index);
    int32_t least = 0, most = (int32_t)LAYER_OPAQUE;
    if (s.slid == PART_OPTION) {
        layout_option_range(s.slid_index, &least, &most);
        s.option[s.slid_index] = layout_slider_value(track, x, least, most);
    } else {
        s.doc.layer[s.doc.active].opacity = (uint32_t)layout_slider_value(track, x, least, most);
        app_changed_everything();
    }
    s.stale = true;
}

static void press_tool(uint32_t index) {
    s.tool = index;
}

static void press_option(uint32_t index) {
    s.slid = PART_OPTION, s.slid_index = index;
    slide_to(s.at_x);
}

static void press_filled(uint32_t index) {
    (void)index;
    s.filled = !s.filled;
}

static void press_eye(uint32_t index) {
    app_keep_look(index);
    s.doc.layer[index].visible = !s.doc.layer[index].visible;
    app_changed_everything();
}

static void press_layer(uint32_t index) {
    s.doc.active = index;
}

static void press_layer_opacity(uint32_t index) {
    app_keep_look(s.doc.active);
    s.slid = PART_LAYER_OPACITY, s.slid_index = index;
    slide_to(s.at_x);
}

static void press_blend(uint32_t index) {
    (void)index;
    app_keep_look(s.doc.active);
    s.doc.layer[s.doc.active].blend = (s.doc.layer[s.doc.active].blend + 1u) % BLENDS;
    app_changed_everything();
}

static void press_layer_button(uint32_t index) {
    static const uint32_t commands[LAYOUT_LAYER_BUTTONS] = {
        [BUTTON_ADD] = COMMAND_LAYER_ADD,     [BUTTON_DUPLICATE] = COMMAND_LAYER_DUPLICATE, [BUTTON_DELETE] = COMMAND_LAYER_DELETE,
        [BUTTON_RAISE] = COMMAND_LAYER_RAISE, [BUTTON_LOWER] = COMMAND_LAYER_LOWER,         [BUTTON_MERGE] = COMMAND_LAYER_MERGE,
        [BUTTON_FLATTEN] = COMMAND_LAYER_FLATTEN};
    app_run(commands[index]);
}

static void press_foreground(uint32_t index) {
    (void)index;
    app_dialog_open(DIALOG_FOREGROUND, 0);
}

static void press_background(uint32_t index) {
    (void)index;
    app_dialog_open(DIALOG_BACKGROUND, 0);
}

static void press_swap(uint32_t index) {
    uint32_t held = s.foreground;
    (void)index;
    s.foreground = s.background, s.background = held;
}

/* A swatch becomes the foreground colour, or with Shift held the background. */
static void press_swatch(uint32_t index) {
    *(s.shift ? &s.background : &s.foreground) = layout_swatch(index);
}

static void press_canvas(uint32_t index) {
    (void)index;
    app_tool_press(s.pointer);
}

/* What a press on each kind of part does (NULL: nothing). */
static void (*const press_ways[PARTS])(uint32_t index) = {
    [PART_TOOL] = press_tool,
    [PART_OPTION] = press_option,
    [PART_FILLED] = press_filled,
    [PART_EYE] = press_eye,
    [PART_LAYER] = press_layer,
    [PART_LAYER_OPACITY] = press_layer_opacity,
    [PART_BLEND] = press_blend,
    [PART_LAYER_BUTTON] = press_layer_button,
    [PART_FOREGROUND] = press_foreground,
    [PART_BACKGROUND] = press_background,
    [PART_SWAP] = press_swap,
    [PART_SWATCH] = press_swatch,
    [PART_CANVAS] = press_canvas,
};

/* ── the pointer ───────────────────────────────────────────────────────── */

static struct layout_hit hit_under_the_pointer(void) {
    struct layout l = app_layout();
    return layout_hit_at(&l, s.at_x, s.at_y);
}

static void on_press(void) {
    struct layout_hit hit = hit_under_the_pointer();
    s.note[0] = '\0';
    if (press_ways[hit.part] != NULL) {
        press_ways[hit.part](hit.index);
        s.stale = true;
    }
}

/* The pointer moved with the button held: the tool on the picture goes on, or the slider follows. */
static void on_drag(void) {
    if (s.working) {
        app_tool_drag(s.pointer);
    } else if (s.slid != PART_NOTHING) {
        slide_to(s.at_x);
    }
}

static void on_release(void) {
    if (s.working) {
        app_tool_release();
    }
    s.slid = PART_NOTHING;
}

/* The wheel: over the layers it moves their list, anywhere else it zooms about the pointer. */
static void on_wheel(bool up) {
    struct layout l = app_layout();
    if (s.at_x >= layout_box(&l, PART_LAYERS_PANEL, 0).x) {
        uint32_t furthest = s.doc.count > layout_rows(&l) ? s.doc.count - layout_rows(&l) : 0;
        s.layer_scroll = up ? (s.layer_scroll > 0 ? s.layer_scroll - 1u : 0) : (s.layer_scroll < furthest ? s.layer_scroll + 1u : furthest);
        s.stale = true;
        return;
    }
    app_zoom_to(zoom_step(s.view.zoom, up ? 1 : -1), s.at_x, s.at_y);
}

/* The right-click menu's share of a pointer event: true when it was its own. A right press on the picture opens it. */
static bool the_popup_took(const struct window_event *ev, uint32_t fresh) {
    struct canvas_rect window = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height};
    struct ui_popup_result r = {0};
    if (s.popup.open) {
        r = ui_popup_pointer(&s.popup, ev->x, ev->y, ev->buttons);
        s.stale = s.stale || r.changed || r.taken;
    }
    if (r.chosen != 0) {
        app_run(r.chosen);
    }
    if (!r.taken && (fresh & RIGHT_BUTTON) != 0 && hit_under_the_pointer().part == PART_CANVAS) {
        ui_popup_open(&s.popup, &s.font, popup_items, sizeof popup_items / sizeof popup_items[0], window, ev->x, ev->y);
        s.stale = true;
        return true;
    }
    return r.taken;
}

/* The menus have the pointer first, but not while a tool or a slider is at work. True when the event was theirs. */
static bool the_menus_took(const struct window_event *ev, uint32_t fresh) {
    struct ui_menu_result m;
    if (s.working || s.slid != PART_NOTHING) {
        return false;
    }
    if (the_popup_took(ev, fresh)) {
        return true;
    }
    m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    if (m.chosen != 0) {
        app_run(m.chosen);
    }
    s.stale = s.stale || m.taken || m.changed;
    return m.taken || m.changed || m.chosen != 0;
}

static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~s.buttons;
    s.buttons = ev->buttons, s.at_x = ev->x, s.at_y = ev->y;
    s.over = zoom_to_picture(&s.view, app_space(), ev->x, ev->y, &s.pointer) && hit_under_the_pointer().part == PART_CANVAS;
    s.status_stale = true;
    if (s.dialog.kind != DIALOG_CLOSED) {
        app_dialog_pointer(ev, fresh);
    } else if (the_menus_took(ev, fresh)) {
        return;
    } else if ((fresh & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        on_wheel((fresh & WHEEL_UP) != 0);
    } else if ((fresh & 1u) != 0) {
        on_press();
    } else if ((ev->buttons & 1u) != 0) {
        on_drag();
    } else {
        on_release();
    }
}

/* ── the keys ──────────────────────────────────────────────────────────── */

/* Whether the key is one that is held with others, noted as it goes down and up. */
static bool is_a_modifier(const struct window_event *ev) {
    if (ev->keysym == KEY_CONTROL_L || ev->keysym == KEY_CONTROL_R) {
        s.control = ev->down != 0;
        return true;
    }
    if (ev->keysym == KEY_SHIFT_L || ev->keysym == KEY_SHIFT_R) {
        s.shift = ev->down != 0;
        return true;
    }
    return false;
}

/* The keys that are no command: the arrows move the picture, Escape shuts the menus. True when the key was one of them. */
static bool moved_or_shut(uint32_t keysym) {
    int32_t dx = keysym == KEY_LEFT ? PAN_STEP : keysym == KEY_RIGHT ? -PAN_STEP : 0;
    int32_t dy = keysym == KEY_UP ? PAN_STEP : keysym == KEY_DOWN ? -PAN_STEP : 0;
    if (keysym == KEY_ESCAPE) {
        ui_menu_close(&s.menu);
        ui_popup_close(&s.popup);
    } else if (dx == 0 && dy == 0) {
        return false;
    } else {
        (void)view_pan_by(&s.view, app_space(), dx, dy);
    }
    s.stale = true;
    return true;
}

/* A key going down: a dialog's own while one is open; else an arrow, Escape or a command (commands.h). Nothing interrupts a tool at work. */
static void on_key(const struct window_event *ev) {
    uint32_t command;
    if (is_a_modifier(ev) || ev->down == 0) {
        return;
    }
    if (s.dialog.kind != DIALOG_CLOSED) {
        app_dialog_key(ev->keysym);
        return;
    }
    if (s.working || moved_or_shut(ev->keysym)) {
        return;
    }
    command = command_for_key(ev->keysym, s.control, s.shift);
    if (command != COMMAND_NONE) {
        app_run(command);
    }
}

/* The desktop asks for a window of that size: the window takes it, and the
 * picture is kept within its edges. Sizes too small for the panels, and
 * refused ones, change nothing. */
static void take_size(int32_t width, int32_t height) {
    struct layout l;
    if (width < LAYOUT_LEAST_W || height < LAYOUT_LEAST_H || ui_window_resize(&s.ui, &s.win, width, height) != 0) {
        return;
    }
    view_clamp(&s.view, app_space());
    l = app_layout();
    s.layer_scroll = layout_scroll_to(&l, s.doc.active);
    s.stale = true;
}

static void on_event(const struct window_event *ev) {
    switch (ev->kind) {
    case EV_POINTER: on_pointer(ev); break;
    case EV_KEY: on_key(ev); break;
    case EV_CONFIGURE: take_size(ev->x, ev->y); break;
    case EV_LOOK: s.stale = true; break;
    default: break;
    }
}

static bool is_out_of_date(void) {
    return s.stale || s.status_stale || s.show.w > 0;
}

/* Events are taken while there are any, and the window is drawn once they
 * are all taken: a drag's many moves make one picture, not one each. */
static void take_events(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, is_out_of_date() ? 0 : 1000);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        } else if (is_out_of_date()) {
            app_draw();
        }
    }
}

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* The window opened, and a white picture made in it. False with errno when either cannot be. */
static bool open_the_window(void) {
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, LAYOUT_START_W, LAYOUT_START_H, "Image Editor") != 0) {
        return false;
    }
    ui_window_resizable(&s.ui, &s.win);
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, sizeof titles / sizeof titles[0]);
    undo_begin(&s.undo, UNDO_BYTES);
    if (!app_start_blank(START_PICTURE_W, START_PICTURE_H)) {
        errno = ENOMEM;
        return false;
    }
    return true;
}

/* Everything the program holds given back. */
static void let_go(void) {
    undo_end(&s.undo);
    doc_end(&s.doc);
    select_end(&s.selection), select_end(&s.selection_before);
    free(s.flat), free(s.before), free(s.cover.px), free(s.clip);
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-image: no font\n");
        return 1;
    }
    if (!open_the_window()) {
        fprintf(stderr, "rio-image: %s\n", strerror(errno));
        return 1;
    }
    if (argc > 1) {
        app_open_path(argv[1]);
    }
    s.stale = true;
    take_events();
    let_go();
    return 0;
}
