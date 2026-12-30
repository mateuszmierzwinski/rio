/* app_doc — the document as the image editor's window keeps it (app.h): its
 * buffers, the steps back, and what is out of date on the screen. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"

void app_note(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(s.note, sizeof s.note, format, arguments);
    va_end(arguments);
    s.status_stale = true;
}

const char *app_leaf(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

struct layout app_layout(void) {
    return (struct layout){s.win.canvas.width, s.win.canvas.height, s.doc.count, s.layer_scroll};
}

struct canvas_rect app_space(void) {
    struct layout l = app_layout();
    return layout_box(&l, PART_CANVAS, 0);
}

struct canvas_rect app_whole(void) {
    return (struct canvas_rect){0, 0, s.doc.width, s.doc.height};
}

struct canvas_rect app_selected_area(void) {
    return doc_clip(s.doc.width, s.doc.height, select_area(&s.selection));
}

struct tools_target app_target(void) {
    return (struct tools_target){s.doc.layer[s.doc.active].px, s.before, s.doc.width, s.doc.height, &s.selection};
}

void app_changed_pixels(struct canvas_rect area) {
    area = doc_clip(s.doc.width, s.doc.height, area);
    s.recompose = draw_union(s.recompose, area);
    s.show = draw_union(s.show, area);
}

void app_changed_everything(void) {
    s.recompose = app_whole();
    s.stale = true;
}

/* The three buffers of the document's size made anew when it is not theirs. False with no memory. */
static bool fit_buffers(void) {
    size_t pixels = doc_pixels(&s.doc);
    if (s.cover.px != NULL && s.cover.width == s.doc.width && s.cover.height == s.doc.height) {
        return true;
    }
    free(s.flat), free(s.before), free(s.cover.px);
    s.flat = malloc(pixels * sizeof *s.flat);
    s.before = malloc(pixels * sizeof *s.before);
    s.cover = (struct canvas){calloc(pixels, sizeof(uint32_t)), s.doc.width, s.doc.height, s.doc.width};
    return s.flat != NULL && s.before != NULL && s.cover.px != NULL;
}

/* The selection made the document's size (nothing selected) when it is not. False with no memory. */
static bool fit_selection(void) {
    if (s.selection.mask != NULL && s.selection.width == s.doc.width && s.selection.height == s.doc.height) {
        return true;
    }
    select_end(&s.selection);
    return select_begin(&s.selection, s.doc.width, s.doc.height);
}

/* The buffers and the selection made the document's size. When there is no
 * memory for that the last step is taken back (the document as it was did
 * fit); when even that cannot be, the program has nothing to work on and
 * closes. True when they fit the document as it was changed. */
static bool fit_or_step_back(void) {
    if (fit_buffers() && fit_selection()) {
        return true;
    }
    app_note("No memory for a picture of this size.");
    if (!undo_back(&s.undo, &s.doc, &s.selection) || !fit_buffers() || !fit_selection()) {
        s.closing = true;
    }
    return false;
}

bool app_refit(void) {
    struct layout l;
    bool fitted = fit_or_step_back();
    s.doc.active = s.doc.active < s.doc.count ? s.doc.active : 0;
    s.view.picture_w = s.doc.width, s.view.picture_h = s.doc.height;
    view_clamp(&s.view, app_space());
    l = app_layout();
    s.layer_scroll = layout_scroll_to(&l, s.doc.active);
    s.working = false;
    app_changed_everything();
    return fitted;
}

bool app_adopt(struct document *fresh, const char *path) {
    struct document was = s.doc;
    s.doc = *fresh;
    if (!fit_buffers() || !fit_selection()) {
        s.doc = was;
        doc_end(fresh);
        (void)app_refit();
        return false;
    }
    doc_end(&was);
    undo_end(&s.undo);
    select_none(&s.selection);
    s.view = (struct view){s.doc.width, s.doc.height, zoom_fitting(s.doc.width, s.doc.height, app_space()), 0, 0};
    snprintf(s.path, sizeof s.path, "%s", path);
    s.changed = false;
    return app_refit();
}

bool app_start_blank(int32_t width, int32_t height) {
    struct document fresh;
    if (!doc_begin(&fresh, width, height) || !doc_add(&fresh, "Background")) {
        return false;
    }
    memset(fresh.layer[0].px, 0xff, doc_pixels(&fresh) * sizeof(uint32_t));
    return app_adopt(&fresh, "");
}

void app_begin_change(void) {
    memcpy(s.before, s.doc.layer[s.doc.active].px, doc_pixels(&s.doc) * sizeof *s.before);
    s.touched = (struct canvas_rect){0, 0, 0, 0};
}

/* Said when a step could not be kept: the history was emptied (undo.h). */
static void say_unless(bool kept) {
    if (!kept) {
        app_note("Too large to step back from: the steps back begin again here.");
    }
}

void app_keep_change(struct canvas_rect area, const struct selection *selection_before) {
    area = doc_clip(s.doc.width, s.doc.height, area);
    say_unless(undo_keep_region(&s.undo, s.doc.active, s.before, s.doc.width, area, selection_before));
    s.changed = true;
    app_changed_pixels(area);
}

void app_drop_change(void) {
    memcpy(s.doc.layer[s.doc.active].px, s.before, doc_pixels(&s.doc) * sizeof *s.before);
    app_changed_everything();
}

void app_keep_document(void) {
    say_unless(undo_keep_document(&s.undo, &s.doc, &s.selection));
    s.changed = true;
}

void app_keep_selection(void) {
    say_unless(undo_keep_selection(&s.undo, &s.selection));
    s.stale = true;
}

void app_keep_look(uint32_t layer) {
    say_unless(undo_keep_look(&s.undo, layer, &s.doc.layer[layer]));
    s.changed = true;
}
