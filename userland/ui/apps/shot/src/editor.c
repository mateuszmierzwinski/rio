#include "editor.h"

#include "keytext.h"
#include "render.h"

static const canvas_color palette[EDITOR_COLOURS] = {0xffe5342bu, 0xffffd60au, 0xff34c759u, 0xff0a84ffu, 0xff000000u, 0xffffffffu};

/* The tools' three thicknesses; the text tool's are its letters' heights. */
static const int32_t thickness[EDITOR_TOOLS][EDITOR_SIZES] = {
    [TOOL_PEN] = {3, 6, 12}, [TOOL_HIGHLIGHT] = {14, 24, 36}, [TOOL_ARROW] = {3, 5, 8},
    [TOOL_BOX] = {2, 4, 8},  [TOOL_TEXT] = {20, 32, 48},      [TOOL_ERASER] = {0, 0, 0},
};

static const enum mark_kind kind_of_tool[EDITOR_TOOLS] = {
    [TOOL_PEN] = MARK_PEN, [TOOL_HIGHLIGHT] = MARK_HIGHLIGHT, [TOOL_ARROW] = MARK_ARROW,
    [TOOL_BOX] = MARK_BOX, [TOOL_TEXT] = MARK_LABEL,          [TOOL_ERASER] = MARK_PEN,
};

void editor_init(struct editor *e, const struct canvas_font *font) {
    marks_init(&e->marks);
    e->font = font;
    e->tool = TOOL_PEN, e->colour = 0, e->size = 1;
    e->doing = EDITOR_IDLE, e->held = MARK_NONE;
    e->from = e->last = (struct geom_point){0, 0};
}

void editor_free(struct editor *e) {
    marks_free(&e->marks);
    e->doing = EDITOR_IDLE, e->held = MARK_NONE;
}

canvas_color editor_colour(uint32_t index) {
    return palette[index < EDITOR_COLOURS ? index : 0];
}

int32_t editor_thickness(enum editor_tool tool, uint32_t size) {
    return (uint32_t)tool < EDITOR_TOOLS && size < EDITOR_SIZES ? thickness[tool][size] : 0;
}

bool editor_settle(struct editor *e) {
    bool kept = false;
    if (e->doing == EDITOR_MOVING) {
        (void)marks_drop(&e->marks, e->held, e->last.x - e->from.x, e->last.y - e->from.y);
    } else if (e->doing == EDITOR_DRAWING || e->doing == EDITOR_TYPING) {
        kept = marks_finish(&e->marks);
    }
    e->doing = EDITOR_IDLE, e->held = MARK_NONE;
    return kept;
}

bool editor_choose_tool(struct editor *e, enum editor_tool tool) {
    if ((uint32_t)tool >= EDITOR_TOOLS) {
        return false;
    }
    (void)editor_settle(e);
    e->tool = tool;
    return true;
}

bool editor_choose_colour(struct editor *e, uint32_t colour) {
    if (colour >= EDITOR_COLOURS) {
        return false;
    }
    (void)editor_settle(e);
    e->colour = colour;
    return true;
}

bool editor_choose_size(struct editor *e, uint32_t size) {
    if (size >= EDITOR_SIZES) {
        return false;
    }
    (void)editor_settle(e);
    e->size = size;
    return true;
}

/* The mark under the pointer hidden, if there is one. */
static bool erase_at(struct editor *e, struct geom_point at) {
    return marks_erase(&e->marks, marks_hit(&e->marks, at, EDITOR_ERASER_SLACK));
}

/* The text tool's press: hold of the label there, or a new label's caret. */
static bool press_with_text(struct editor *e, struct geom_point at) {
    int32_t label = marks_label_at(&e->marks, at);
    if (label != MARK_NONE) {
        e->doing = EDITOR_MOVING, e->held = label, e->from = e->last = at;
        return false;
    }
    if (!marks_begin(&e->marks, MARK_LABEL, editor_colour(e->colour), editor_thickness(TOOL_TEXT, e->size), at)) {
        return false;
    }
    e->doing = EDITOR_TYPING;
    return true;
}

bool editor_press(struct editor *e, struct geom_point at) {
    bool settled = editor_settle(e);
    if (e->tool == TOOL_TEXT) {
        return press_with_text(e, at) || settled;
    }
    if (e->tool == TOOL_ERASER) {
        e->doing = EDITOR_ERASING;
        return erase_at(e, at) || settled;
    }
    if (marks_begin(&e->marks, kind_of_tool[e->tool], editor_colour(e->colour), editor_thickness(e->tool, e->size), at)) {
        e->doing = EDITOR_DRAWING;
        return true;
    }
    return settled;
}

bool editor_move(struct editor *e, struct geom_point at) {
    bool changed = false;
    if (e->doing == EDITOR_DRAWING) {
        changed = marks_extend(&e->marks, at);
    } else if (e->doing == EDITOR_ERASING) {
        changed = erase_at(e, at);
    } else if (e->doing == EDITOR_MOVING && (at.x != e->last.x || at.y != e->last.y)) {
        changed = marks_drag(&e->marks, e->held, at.x - e->last.x, at.y - e->last.y);
        e->last = at;
    }
    return changed;
}

bool editor_release(struct editor *e, struct geom_point at) {
    bool changed = editor_move(e, at);
    if (e->doing == EDITOR_TYPING || e->doing == EDITOR_IDLE) {
        return changed;
    }
    (void)editor_settle(e); /* a line of no length goes: the sheet changes either way */
    return true;
}

/* The open label measured again after its words changed. */
static void measure(struct editor *e) {
    const struct mark *k = marks_open(&e->marks);
    int32_t width = 0, height = 0;
    if (k != NULL) {
        render_label_size(e->font, k->size, k->text, &width, &height);
        marks_measure(&e->marks, width, height);
    }
}

bool editor_key(struct editor *e, uint32_t keysym) {
    char typed[5];
    if (e->doing != EDITOR_TYPING) {
        return false;
    }
    if (keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER) {
        (void)editor_settle(e);
    } else if (keysym == KEY_ESCAPE) {
        marks_abandon(&e->marks);
        e->doing = EDITOR_IDLE;
    } else if (keysym == KEY_BACKSPACE) {
        (void)marks_untype(&e->marks);
    } else if (keytext_of(keysym, typed) != 0) {
        (void)marks_type(&e->marks, typed);
    }
    measure(e);
    return true;
}

bool editor_undo(struct editor *e) {
    (void)editor_settle(e);
    return marks_undo(&e->marks);
}

bool editor_redo(struct editor *e) {
    (void)editor_settle(e);
    return marks_redo(&e->marks);
}

void editor_discard(struct editor *e) {
    uint32_t changes = e->marks.changes;
    marks_free(&e->marks);
    e->marks.changes = changes + 1u;
    e->doing = EDITOR_IDLE, e->held = MARK_NONE;
}
