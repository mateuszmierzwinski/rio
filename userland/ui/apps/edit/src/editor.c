#include "editor.h"

#include <stdlib.h>

#include "cursor.h"

bool editor_init(struct editor *e, const char *text, uint32_t n) {
    *e = (struct editor){0};
    history_init(&e->past);
    return buffer_init(&e->text, text, n);
}

void editor_free(struct editor *e) {
    buffer_free(&e->text);
    history_free(&e->past);
}

bool editor_selection(const struct editor *e, uint32_t *from, uint32_t *to) {
    *from = e->caret < e->anchor ? e->caret : e->anchor;
    *to = e->caret < e->anchor ? e->anchor : e->caret;
    return *from != *to;
}

/* The selection taken out, the caret where it was; false when there was none. */
static bool erase_selection(struct editor *e) {
    uint32_t from, to;
    if (!editor_selection(e, &from, &to)) {
        return false;
    }
    history_delete(&e->past, &e->text, from, to - from);
    e->caret = from, e->anchor = from;
    return true;
}

/* Whether `n` more bytes fit once the selection is gone: asked before anything is erased. */
static bool fits(const struct editor *e, uint32_t n) {
    uint32_t from, to;
    (void)editor_selection(e, &from, &to);
    return n <= BUFFER_BYTES_MAX - (e->text.length - (to - from));
}

/* Text in place of the selection, as a new group; `typed` lets it join the typing before it. */
static bool replace_selection(struct editor *e, const char *text, uint32_t n, bool typed) {
    if (!fits(e, n)) {
        return false;
    }
    e->erasing = false;
    history_begin(&e->past);
    (void)erase_selection(e);
    if (!history_insert(&e->past, &e->text, e->caret, text, n, typed)) {
        return false;
    }
    e->caret += n, e->anchor = e->caret;
    return true;
}

bool editor_type(struct editor *e, const char *text, uint32_t n) {
    return replace_selection(e, text, n, true);
}

bool editor_put(struct editor *e, const char *text, uint32_t n) {
    return replace_selection(e, text, n, false);
}

bool editor_replace(struct editor *e, uint32_t from, uint32_t to, const char *text, uint32_t n) {
    bool put;
    to = to < e->text.length ? to : e->text.length;
    from = from < to ? from : to;
    if (n > BUFFER_BYTES_MAX - (e->text.length - (to - from))) {
        return false;
    }
    e->erasing = false;
    history_begin(&e->past);
    history_delete(&e->past, &e->text, from, to - from);
    put = history_insert(&e->past, &e->text, from, text, n, false);
    e->caret = from + (put ? n : 0u), e->anchor = e->caret;
    return put;
}

/* The character before or after the caret erased. Erasing one after another is one group for undo. */
static bool erase_a_character(struct editor *e, bool forward) {
    uint32_t from = forward ? e->caret : cursor_prev(&e->text, e->caret);
    uint32_t to = forward ? cursor_next(&e->text, e->caret) : e->caret;
    if (from == to) {
        return false;
    }
    if (!e->erasing) {
        history_begin(&e->past);
    }
    history_delete(&e->past, &e->text, from, to - from);
    e->caret = from, e->anchor = from;
    e->erasing = true;
    return true;
}

bool editor_erase(struct editor *e, bool forward) {
    uint32_t from, to;
    if (!editor_selection(e, &from, &to)) {
        return erase_a_character(e, forward);
    }
    e->erasing = false;
    history_begin(&e->past);
    return erase_selection(e);
}

/* Left and right step a character, or go to the end of a selection that is being let go. */
static uint32_t step_target(const struct editor *e, bool right, bool extend) {
    uint32_t from, to;
    if (!extend && editor_selection(e, &from, &to)) {
        return right ? to : from;
    }
    return right ? cursor_next(&e->text, e->caret) : cursor_prev(&e->text, e->caret);
}

uint32_t editor_target(const struct editor *e, enum editor_motion motion, bool extend) {
    switch (motion) {
    case MOVE_LEFT: return step_target(e, false, extend);
    case MOVE_RIGHT: return step_target(e, true, extend);
    case MOVE_WORD_LEFT: return cursor_word_left(&e->text, e->caret);
    case MOVE_WORD_RIGHT: return cursor_word_right(&e->text, e->caret);
    case MOVE_TEXT_START: return 0;
    case MOVE_TEXT_END: return e->text.length;
    default: return e->caret;
    }
}

void editor_go(struct editor *e, uint32_t at, bool extend) {
    e->caret = cursor_snap(&e->text, at);
    e->anchor = extend ? e->anchor : e->caret;
    e->erasing = false;
}

void editor_select_all(struct editor *e) {
    e->anchor = 0, e->caret = e->text.length;
    e->erasing = false;
}

void editor_select_word(struct editor *e, uint32_t at) {
    cursor_word_at(&e->text, at, &e->anchor, &e->caret);
    e->erasing = false;
}

void editor_selected_lines(const struct editor *e, uint32_t *from, uint32_t *to) {
    const struct buffer *b = &e->text;
    uint32_t begins, ends, first, last;
    (void)editor_selection(e, &begins, &ends);
    first = buffer_line_of(b, begins), last = buffer_line_of(b, ends);
    if (last > first && ends == buffer_line_start(b, last)) {
        last--;
    }
    *from = buffer_line_start(b, first), *to = buffer_line_end(b, last);
}

void editor_select(struct editor *e, uint32_t anchor, uint32_t caret) {
    e->anchor = cursor_snap(&e->text, anchor), e->caret = cursor_snap(&e->text, caret);
    e->erasing = false;
}

/* Where the line after `line` begins: the text's end after the last. */
static uint32_t start_after(const struct buffer *b, uint32_t line) {
    return line + 1u < b->lines ? buffer_line_start(b, line + 1u) : b->length;
}

void editor_select_lines(struct editor *e, uint32_t began, uint32_t reached) {
    const struct buffer *b = &e->text;
    if (reached == began) {
        editor_select(e, buffer_line_start(b, began), buffer_line_start(b, began));
    } else if (reached > began) {
        editor_select(e, buffer_line_start(b, began), start_after(b, reached));
    } else {
        editor_select(e, start_after(b, began), buffer_line_start(b, reached));
    }
}

char *editor_selected(const struct editor *e, uint32_t *n) {
    uint32_t from, to;
    char *copy = editor_selection(e, &from, &to) ? malloc(to - from) : NULL;
    *n = copy != NULL ? buffer_copy(&e->text, from, to - from, copy) : 0;
    return copy;
}

/* After the history moved the text: the caret where the change ended, nothing selected. */
static void settle_the_caret(struct editor *e, uint32_t at) {
    e->caret = cursor_snap(&e->text, at);
    e->anchor = e->caret, e->erasing = false;
}

bool editor_undo(struct editor *e) {
    uint32_t at = e->caret;
    bool undone = history_undo(&e->past, &e->text, &at);
    settle_the_caret(e, at);
    return undone;
}

bool editor_redo(struct editor *e) {
    uint32_t at = e->caret;
    bool redone = history_redo(&e->past, &e->text, &at);
    settle_the_caret(e, at);
    return redone;
}

void editor_saved(struct editor *e) {
    history_saved(&e->past);
    e->erasing = false;
}

bool editor_modified(const struct editor *e) {
    return history_modified(&e->past);
}
