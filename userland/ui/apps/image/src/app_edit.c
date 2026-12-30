/* app_edit — what the image editor's Edit, Select, Layer, Image, Colours
 * and View menus do (app.h). Each command is one small function; the table
 * at the end gives them by number. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "transform.h"

/* ── Edit ──────────────────────────────────────────────────────────────── */

static void undo(void) {
    if (!undo_back(&s.undo, &s.doc, &s.selection)) {
        app_note("Nothing to step back to.");
    }
    s.changed = true;
    (void)app_refit();
}

static void redo(void) {
    if (!undo_forward(&s.undo, &s.doc, &s.selection)) {
        app_note("Nothing to step forward to.");
    }
    s.changed = true;
    (void)app_refit();
}

static void copy(void) {
    struct tools_target t = app_target();
    free(s.clip);
    s.clip = tools_lifted(&t, &s.clip_area);
    app_note(s.clip != NULL ? "Copied." : "No memory to copy with.");
}

/* What the selection covers of the active layer made see-through; one step back. */
static void clear(void) {
    struct tools_target t = app_target();
    app_begin_change();
    tools_clear(&t);
    app_keep_change(app_selected_area(), NULL);
}

static void cut(void) {
    copy();
    if (s.clip != NULL) {
        clear();
    }
}

/* What was copied becomes a new layer above the active one, where it was. */
static void paste(void) {
    if (s.clip == NULL) {
        app_note("Nothing was copied.");
        return;
    }
    app_keep_document();
    if (!doc_add(&s.doc, "Pasted")) {
        undo_drop_newest(&s.undo);
        app_note("No room for another layer.");
        return;
    }
    tools_put(s.doc.layer[s.doc.active].px, s.doc.width, s.doc.height, s.clip, s.clip_area);
    (void)app_refit();
}

/* What the selection covers filled with the foreground colour at the tool's opacity. */
static void fill(void) {
    struct tools_target t = app_target();
    struct tools_ink ink = {.color = s.foreground, .opacity = (uint32_t)s.option[OPTION_OPACITY]};
    app_begin_change();
    tools_gradient(&t, (struct draw_point){0, 0}, (struct draw_point){0, 0}, s.foreground, &ink);
    app_keep_change(app_selected_area(), NULL);
}

/* ── Select ────────────────────────────────────────────────────────────── */

static void select_everything(void) {
    app_keep_selection();
    select_all(&s.selection);
}

static void select_nothing(void) {
    app_keep_selection();
    select_none(&s.selection);
}

static void select_the_rest(void) {
    app_keep_selection();
    select_invert(&s.selection);
}

/* ── Layer ─────────────────────────────────────────────────────────────── */

/* One of the document's own changes to its layers, kept as a step back; said when it cannot be done. */
static void change_layers(bool (*change)(struct document *d), const char *refusal) {
    app_keep_document();
    if (!change(&s.doc)) {
        undo_drop_newest(&s.undo);
        app_note("%s", refusal);
    }
    (void)app_refit();
}

/* A see-through layer above the active one, named by how many there now are. */
static bool add_named(struct document *d) {
    char name[LAYER_NAME];
    snprintf(name, sizeof name, "Layer %u", d->count + 1u);
    return doc_add(d, name);
}

static void layer_add(void) {
    change_layers(add_named, "No room for another layer.");
}

static void layer_duplicate(void) {
    change_layers(doc_duplicate, "No room for another layer.");
}

static void layer_delete(void) {
    change_layers(doc_delete, "The last layer stays.");
}

static void layer_raise(void) {
    change_layers(doc_raise, "It is the top layer.");
}

static void layer_lower(void) {
    change_layers(doc_lower, "It is the bottom layer.");
}

static void layer_merge(void) {
    change_layers(doc_merge_down, "There is no layer under it.");
}

static void layer_flatten(void) {
    change_layers(doc_flatten, "No memory to flatten with.");
}

static void layer_show(void) {
    app_keep_look(s.doc.active);
    s.doc.layer[s.doc.active].visible = !s.doc.layer[s.doc.active].visible;
    app_changed_everything();
}

/* ── Image ─────────────────────────────────────────────────────────────── */

void app_transform(const struct transform *t) {
    app_keep_document();
    if (!transform_document(&s.doc, t)) {
        undo_drop_newest(&s.undo);
        app_note("That size is past the limits, or there is no memory for it.");
    }
    (void)app_refit();
}

static void turn(enum transform_turn way) {
    struct transform t = {.kind = TRANSFORM_TURN, .turn = way};
    app_transform(&t);
}

static void turn_right(void) {
    turn(TURN_RIGHT);
}

static void turn_left(void) {
    turn(TURN_LEFT);
}

static void turn_half(void) {
    turn(TURN_HALF);
}

static void flip(bool upside_down) {
    app_keep_document();
    transform_flip_document(&s.doc, upside_down);
    (void)app_refit();
}

static void flip_sideways(void) {
    flip(false);
}

static void flip_upside_down(void) {
    flip(true);
}

/* The picture cut down to the selection's bounds. */
static void crop(void) {
    struct canvas_rect bounds = select_bounds(&s.selection);
    struct transform t = {.kind = TRANSFORM_RESIZE, .width = bounds.w, .height = bounds.h, .x = -bounds.x, .y = -bounds.y};
    if (!s.selection.any) {
        app_note("Select what to keep first.");
        return;
    }
    app_transform(&t);
}

static void scale(void) {
    app_dialog_open(DIALOG_SCALE, 0);
}

static void canvas_size(void) {
    app_dialog_open(DIALOG_CANVAS_SIZE, 0);
}

/* ── Colours ───────────────────────────────────────────────────────────── */

/* An adjustment with no settings done at once to what the selection covers of the active layer. */
static void adjust_at_once(uint32_t kind) {
    struct adjust a = {.kind = kind};
    struct canvas_rect area = app_selected_area();
    app_begin_change();
    adjust_apply(s.doc.layer[s.doc.active].px, s.before, s.doc.width, &s.selection, area, &a);
    app_keep_change(area, NULL);
}

static void invert(void) {
    adjust_at_once(ADJUST_INVERT);
}

static void desaturate(void) {
    adjust_at_once(ADJUST_DESATURATE);
}

static void brightness(void) {
    app_dialog_open(DIALOG_ADJUST, ADJUST_BRIGHTNESS_CONTRAST);
}

static void hue(void) {
    app_dialog_open(DIALOG_ADJUST, ADJUST_HUE_SATURATION);
}

static void levels(void) {
    app_dialog_open(DIALOG_ADJUST, ADJUST_LEVELS);
}

/* ── View ──────────────────────────────────────────────────────────────── */

void app_zoom_to(uint32_t zoom, int32_t x, int32_t y) {
    zoom_set(&s.view, app_space(), zoom, x, y);
    s.stale = true;
}

/* The zoom set with the middle of the picture's space kept where it is. */
static void zoom_about_the_middle(uint32_t zoom) {
    struct canvas_rect space = app_space();
    app_zoom_to(zoom, space.x + space.w / 2, space.y + space.h / 2);
}

static void zoom_in(void) {
    zoom_about_the_middle(zoom_step(s.view.zoom, 1));
}

static void zoom_out(void) {
    zoom_about_the_middle(zoom_step(s.view.zoom, -1));
}

static void zoom_actual(void) {
    zoom_about_the_middle(ZOOM_ACTUAL);
}

static void zoom_fit(void) {
    zoom_about_the_middle(zoom_fitting(s.doc.width, s.doc.height, app_space()));
}

static void new_picture(void) {
    app_dialog_open(DIALOG_NEW, 0);
}

static app_command *const ways[COMMANDS] = {
    [COMMAND_NEW] = new_picture,
    [COMMAND_UNDO] = undo,
    [COMMAND_REDO] = redo,
    [COMMAND_CUT] = cut,
    [COMMAND_COPY] = copy,
    [COMMAND_PASTE] = paste,
    [COMMAND_CLEAR] = clear,
    [COMMAND_FILL] = fill,
    [COMMAND_SELECT_ALL] = select_everything,
    [COMMAND_SELECT_NONE] = select_nothing,
    [COMMAND_SELECT_INVERT] = select_the_rest,
    [COMMAND_LAYER_ADD] = layer_add,
    [COMMAND_LAYER_DUPLICATE] = layer_duplicate,
    [COMMAND_LAYER_DELETE] = layer_delete,
    [COMMAND_LAYER_RAISE] = layer_raise,
    [COMMAND_LAYER_LOWER] = layer_lower,
    [COMMAND_LAYER_MERGE] = layer_merge,
    [COMMAND_LAYER_FLATTEN] = layer_flatten,
    [COMMAND_LAYER_SHOW] = layer_show,
    [COMMAND_SCALE] = scale,
    [COMMAND_CANVAS_SIZE] = canvas_size,
    [COMMAND_CROP] = crop,
    [COMMAND_TURN_RIGHT] = turn_right,
    [COMMAND_TURN_LEFT] = turn_left,
    [COMMAND_TURN_HALF] = turn_half,
    [COMMAND_FLIP_SIDEWAYS] = flip_sideways,
    [COMMAND_FLIP_UPSIDE_DOWN] = flip_upside_down,
    [COMMAND_BRIGHTNESS] = brightness,
    [COMMAND_HUE] = hue,
    [COMMAND_INVERT] = invert,
    [COMMAND_DESATURATE] = desaturate,
    [COMMAND_LEVELS] = levels,
    [COMMAND_ZOOM_IN] = zoom_in,
    [COMMAND_ZOOM_OUT] = zoom_out,
    [COMMAND_ZOOM_ACTUAL] = zoom_actual,
    [COMMAND_ZOOM_FIT] = zoom_fit,
};

app_command *app_edit_command(uint32_t command) {
    return command < COMMANDS ? ways[command] : NULL;
}
