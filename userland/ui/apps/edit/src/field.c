#include "field.h"

#include <string.h>

#include "keys.h"
#include "utf8.h"

/* How many of the `n` bytes are the first line's and no control character's, ending between characters. */
static uint32_t one_line_of(const char *text, uint32_t n) {
    uint32_t end = 0;
    while (end < n && (unsigned char)text[end] >= 0x20u && text[end] != 0x7f) {
        end++;
    }
    return (uint32_t)utf8_cut(text, end);
}

void field_set(struct field *f, const char *text, uint32_t n) {
    uint32_t taken = one_line_of(text, n < FIELD_BYTES - 1u ? n : FIELD_BYTES - 1u);
    memcpy(f->text, text, taken);
    f->text[taken] = '\0';
    f->n = taken, f->caret = taken;
}

bool field_insert(struct field *f, const char *text, uint32_t n) {
    uint32_t taken = one_line_of(text, n);
    if (taken == 0 || taken > FIELD_BYTES - 1u - f->n) {
        return false;
    }
    memmove(f->text + f->caret + taken, f->text + f->caret, f->n - f->caret + 1u);
    memcpy(f->text + f->caret, text, taken);
    f->n += taken, f->caret += taken;
    return true;
}

/* The caret one character back or on; where it is at an end. */
static uint32_t stepped(const struct field *f, bool forward) {
    uint32_t at = f->caret;
    if (forward ? at >= f->n : at == 0) {
        return at;
    }
    at += forward ? 1u : (uint32_t)-1;
    while (at > 0 && at < f->n && utf8_is_tail(f->text[at])) {
        at += forward ? 1u : (uint32_t)-1;
    }
    return at;
}

bool field_erase(struct field *f, bool forward) {
    uint32_t other = stepped(f, forward);
    uint32_t from = forward ? f->caret : other, to = forward ? other : f->caret;
    if (from == to) {
        return false;
    }
    memmove(f->text + from, f->text + to, f->n - to + 1u);
    f->n -= to - from, f->caret = from;
    return true;
}

/* The caret where a key that only moves it takes it; where it is for any other key. */
static uint32_t moved_by(const struct field *f, uint32_t keysym) {
    switch (keysym) {
    case KEY_LEFT: return stepped(f, false);
    case KEY_RIGHT: return stepped(f, true);
    case KEY_HOME: return 0;
    case KEY_END: return f->n;
    default: return f->caret;
    }
}

enum field_change field_key(struct field *f, uint32_t keysym) {
    char typed[4];
    uint32_t n = keys_text(keysym, typed), to = moved_by(f, keysym);
    bool erases = keysym == KEY_BACKSPACE || keysym == KEY_DELETE;
    if (erases) {
        return field_erase(f, keysym == KEY_DELETE) ? FIELD_CHANGED : FIELD_AS_IT_WAS;
    }
    if (n != 0) {
        return field_insert(f, typed, n) ? FIELD_CHANGED : FIELD_AS_IT_WAS;
    }
    if (to == f->caret) {
        return FIELD_AS_IT_WAS;
    }
    f->caret = to;
    return FIELD_MOVED;
}
