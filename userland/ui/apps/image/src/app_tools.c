/* app_tools — the image editor's tools on the picture (app.h): what each
 * does when the button goes down on the picture, while the pointer moves
 * with it held, and when it is let go. The pixels' own arithmetic is
 * tools.h's, select.h's and Paint's draw.h's; here they are put to the
 * active layer and the selection, shown, and kept as steps back. */
#include <string.h>

#include "app.h"

#define COVERED 255u /* the colour Paint's pen is given: a cover of everything */

/* What a tool does at each of the three moments (NULL: nothing). */
struct tool_way {
    void (*press)(struct draw_point at);
    void (*drag)(struct draw_point to);
    void (*release)(void);
};

static struct tools_ink ink_in_use(void) {
    return (struct tools_ink){.color = s.foreground, .opacity = (uint32_t)s.option[OPTION_OPACITY], .erase = s.tool == TOOL_ERASER};
}

static struct tools_brush tip_in_use(void) {
    return (struct tools_brush){s.option[OPTION_SIZE], (uint32_t)s.option[OPTION_HARDNESS]};
}

/* Paint's pen at the size in use, as wide as Paint draws at the most. */
static struct draw_pen pen_in_use(void) {
    int32_t size = s.option[OPTION_SIZE];
    return (struct draw_pen){.size = size > DRAW_SIZE_MAX ? DRAW_SIZE_MAX : size, .color = COVERED, .filled = s.filled || s.shift};
}

/* ── the pencil, the brush, the eraser ─────────────────────────────────── */

/* The ink put on through the cover in `area`, and that part shown. */
static void ink_the_cover(struct canvas_rect area) {
    struct tools_target t = app_target();
    struct tools_ink ink = ink_in_use();
    tools_apply(&t, &s.cover, area, &ink);
    s.touched = draw_union(s.touched, area);
    app_changed_pixels(area);
}

/* The stroke's cover carried from a to b: the pencil's hard line by Paint's pen, the others by the soft tip. */
static void cover_between(struct draw_point a, struct draw_point b) {
    struct draw_pen pen = pen_in_use();
    struct tools_brush tip = tip_in_use();
    if (s.tool == TOOL_PENCIL) {
        draw_line(&s.cover, a, b, &pen);
    } else {
        tools_stroke(&s.cover, a, b, &tip);
    }
    ink_the_cover(tools_touched(s.doc.width, s.doc.height, a, b, s.option[OPTION_SIZE]));
}

static void begin_a_stroke(struct draw_point at) {
    app_begin_change();
    cover_between(at, at);
}

static void carry_the_stroke(struct draw_point to) {
    cover_between(s.last, to);
}

/* What was drawn becomes one step back, and the cover is cleared for the next stroke. */
static void keep_what_was_drawn(void) {
    canvas_fill(&s.cover, s.touched, 0);
    app_keep_change(s.touched, NULL);
}

/* ── the line, the rectangle, the ellipse ──────────────────────────────── */

typedef void shape_drawn(struct canvas *, struct draw_point, struct draw_point, const struct draw_pen *);
static shape_drawn *const shapes[TOOLS] = {[TOOL_LINE] = draw_line, [TOOL_RECTANGLE] = draw_rect, [TOOL_ELLIPSE] = draw_ellipse};

/* The shape from where the button went down to the pointer, shown while the
 * button is held: the cover of the shape before is cleared and this one drawn. */
static void stretch_the_shape(struct draw_point to) {
    struct draw_pen pen = pen_in_use();
    struct canvas_rect now = tools_touched(s.doc.width, s.doc.height, s.anchor, to, pen.size);
    canvas_fill(&s.cover, s.previewed, 0);
    shapes[s.tool](&s.cover, s.anchor, to, &pen);
    ink_the_cover(draw_union(s.previewed, now));
    s.previewed = now;
}

static void begin_a_shape(struct draw_point at) {
    app_begin_change();
    s.previewed = (struct canvas_rect){0, 0, 0, 0};
    stretch_the_shape(at);
}

/* ── the bucket and the gradient ───────────────────────────────────────── */

static void pour(struct draw_point at) {
    struct tools_target t = app_target();
    struct tools_ink ink = ink_in_use();
    int64_t reached;
    app_begin_change();
    reached = tools_bucket(&t, at, (uint32_t)s.option[OPTION_TOLERANCE], &ink);
    if (reached < 0) {
        app_note("No memory to fill with.");
    } else if (reached > 0) {
        app_keep_change(app_selected_area(), NULL);
    }
}

/* The gradient from where the button went down to the pointer, over what it was before. */
static void stretch_the_gradient(struct draw_point to) {
    struct tools_target t = app_target();
    struct tools_ink ink = ink_in_use();
    tools_gradient(&t, s.anchor, to, s.background, &ink);
    s.touched = app_selected_area();
    app_changed_pixels(s.touched);
}

static void begin_a_gradient(struct draw_point at) {
    (void)at;
    app_begin_change();
}

static void keep_the_gradient(void) {
    app_keep_change(s.touched, NULL);
}

/* ── the selecting tools ───────────────────────────────────────────────── */

/* Shift held adds to what is selected, Control takes from it. */
static enum select_mode mode_held(void) {
    return s.shift ? SELECT_ADD : s.control ? SELECT_SUBTRACT : SELECT_REPLACE;
}

/* The selection as it is now put aside, for a tool that will change it. False with no memory: the tool does not begin. */
static bool put_the_selection_aside(void) {
    select_end(&s.selection_before);
    if (select_copy(&s.selection_before, &s.selection)) {
        return true;
    }
    app_note("No memory to select with.");
    s.working = false;
    return false;
}

/* The selection made what it was when the tool began, to draw its shape on again. */
static void selection_as_before(void) {
    memcpy(s.selection.mask, s.selection_before.mask, (size_t)s.selection.width * (size_t)s.selection.height);
    s.selection.any = s.selection_before.any;
}

static void add_a_lasso_point(struct draw_point at) {
    if (s.lasso_points < SELECT_POINTS_MAX) {
        s.lasso[s.lasso_points++] = at;
    }
}

static void begin_selecting(struct draw_point at) {
    if (put_the_selection_aside()) {
        s.select_mode = mode_held();
        s.lasso_points = 0;
        add_a_lasso_point(at);
    }
}

/* The box, the oval or the lasso's polygon as far as the pointer, in place of the one before it. */
static void stretch_the_selection(struct draw_point to) {
    bool selected = true;
    selection_as_before();
    if (s.tool == TOOL_SELECT_RECT) {
        selected = select_rect(&s.selection, s.anchor, to, s.select_mode);
    } else if (s.tool == TOOL_SELECT_ELLIPSE) {
        selected = select_ellipse(&s.selection, s.anchor, to, s.select_mode);
    } else {
        add_a_lasso_point(to);
        selected = select_polygon(&s.selection, s.lasso, s.lasso_points, s.select_mode);
    }
    if (!selected) {
        app_note("No memory to select with.");
    }
    s.stale = true;
}

/* The selection that was dragged out is kept as a step back; a press with no drag selects nothing. */
static void keep_the_selection(void) {
    if (s.anchor.x == s.last.x && s.anchor.y == s.last.y && s.select_mode == SELECT_REPLACE) {
        select_none(&s.selection);
    }
    if (!undo_keep_selection(&s.undo, &s.selection_before)) {
        app_note("Too large to step back from: the steps back begin again here.");
    }
    select_end(&s.selection_before);
    s.stale = true;
}

static void wave_the_wand(struct draw_point at) {
    app_keep_selection();
    if (!select_wand(&s.selection, s.doc.layer[s.doc.active].px, at, (uint32_t)s.option[OPTION_TOLERANCE], mode_held())) {
        app_note("No memory to select with.");
    }
}

/* ── moving ────────────────────────────────────────────────────────────── */

static void begin_moving(struct draw_point at) {
    (void)at;
    if (put_the_selection_aside()) {
        app_begin_change();
    }
}

/* What is selected (the whole layer with nothing selected) put as far from where it was as the pointer is from the press. */
static void carry_the_move(struct draw_point to) {
    struct tools_target t = app_target();
    tools_move(&t, to.x - s.anchor.x, to.y - s.anchor.y);
    app_changed_pixels(app_whole());
}

/* The move becomes one step back, and the selection goes with what it held; a press with no drag moved nothing. */
static void keep_the_move(void) {
    bool with_selection = s.selection.any;
    if (s.last.x == s.anchor.x && s.last.y == s.anchor.y) {
        select_end(&s.selection_before);
        return;
    }
    if (with_selection && !select_shift(&s.selection, s.last.x - s.anchor.x, s.last.y - s.anchor.y)) {
        app_note("No memory to move the selection with.");
    }
    app_keep_change(app_whole(), with_selection ? &s.selection_before : NULL);
    select_end(&s.selection_before);
    s.stale = true;
}

/* ── picking, zooming, panning ─────────────────────────────────────────── */

/* The colour seen at the point becomes the foreground colour, or with Shift the background. */
static void take_the_colour(struct draw_point at) {
    uint32_t seen;
    if (at.x < 0 || at.y < 0 || at.x >= s.doc.width || at.y >= s.doc.height) {
        return;
    }
    seen = s.flat[(size_t)at.y * (size_t)s.doc.width + (size_t)at.x];
    if ((seen >> 24) != 0) {
        *(s.shift ? &s.background : &s.foreground) = seen;
        s.stale = true;
    }
}

/* A step in at the pointer; out with Shift or Control held. */
static void zoom_at_the_pointer(struct draw_point at) {
    (void)at;
    app_zoom_to(zoom_step(s.view.zoom, s.shift || s.control ? -1 : 1), s.at_x, s.at_y);
}

static void begin_panning(struct draw_point at) {
    (void)at;
    s.held_x = s.at_x, s.held_y = s.at_y;
}

/* The picture moved as far as the pointer went in the window since the last event. */
static void carry_the_pan(struct draw_point to) {
    (void)to;
    if (view_pan_by(&s.view, app_space(), s.at_x - s.held_x, s.at_y - s.held_y)) {
        s.stale = true;
    }
    s.held_x = s.at_x, s.held_y = s.at_y;
}

static const struct tool_way ways[TOOLS] = {
    [TOOL_SELECT_RECT] = {begin_selecting, stretch_the_selection, keep_the_selection},
    [TOOL_SELECT_ELLIPSE] = {begin_selecting, stretch_the_selection, keep_the_selection},
    [TOOL_LASSO] = {begin_selecting, stretch_the_selection, keep_the_selection},
    [TOOL_WAND] = {wave_the_wand, NULL, NULL},
    [TOOL_MOVE] = {begin_moving, carry_the_move, keep_the_move},
    [TOOL_PENCIL] = {begin_a_stroke, carry_the_stroke, keep_what_was_drawn},
    [TOOL_BRUSH] = {begin_a_stroke, carry_the_stroke, keep_what_was_drawn},
    [TOOL_ERASER] = {begin_a_stroke, carry_the_stroke, keep_what_was_drawn},
    [TOOL_BUCKET] = {pour, NULL, NULL},
    [TOOL_GRADIENT] = {begin_a_gradient, stretch_the_gradient, keep_the_gradient},
    [TOOL_LINE] = {begin_a_shape, stretch_the_shape, keep_what_was_drawn},
    [TOOL_RECTANGLE] = {begin_a_shape, stretch_the_shape, keep_what_was_drawn},
    [TOOL_ELLIPSE] = {begin_a_shape, stretch_the_shape, keep_what_was_drawn},
    [TOOL_PICKER] = {take_the_colour, take_the_colour, NULL},
    [TOOL_ZOOM] = {zoom_at_the_pointer, NULL, NULL},
    [TOOL_PAN] = {begin_panning, carry_the_pan, NULL},
};

void app_tool_press(struct draw_point at) {
    s.working = true;
    s.anchor = s.last = at;
    ways[s.tool].press(at);
}

void app_tool_drag(struct draw_point to) {
    if (ways[s.tool].drag != NULL) {
        ways[s.tool].drag(to);
    }
    s.last = to;
}

void app_tool_release(void) {
    s.working = false;
    if (ways[s.tool].release != NULL) {
        ways[s.tool].release();
    }
}
