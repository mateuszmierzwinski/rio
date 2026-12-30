#include "textarea.h"

#include <string.h>

#include "keys.h"

static bool continues(char c) {
    return ((uint8_t)c & 0xc0u) == 0x80u;
}

void textarea_set(struct textarea *t, const char *text, uint32_t n) {
    uint32_t taken = 0;
    while (taken < n && taken < TEXTAREA_BYTES && text[taken] != '\0') {
        taken++;
    }
    while (taken > 0 && taken < n && continues(text[taken])) {
        taken--;
    }
    memcpy(t->text, text, taken);
    t->text[taken] = '\0';
    t->n = taken, t->caret = t->top = t->column_wanted = 0;
    t->modified = false;
}

bool textarea_insert(struct textarea *t, const char *bytes, uint32_t n) {
    if (n == 0 || n > TEXTAREA_BYTES - t->n || memchr(bytes, '\0', n) != NULL) {
        return false;
    }
    memmove(t->text + t->caret + n, t->text + t->caret, t->n - t->caret + 1u);
    memcpy(t->text + t->caret, bytes, n);
    t->n += n, t->caret += n;
    t->modified = true;
    return true;
}

/* Where the character before `at` begins; `at` itself at the text's beginning. */
static uint32_t before(const struct textarea *t, uint32_t at) {
    at -= at > 0 ? 1u : 0u;
    while (at > 0 && continues(t->text[at])) {
        at--;
    }
    return at;
}

/* Where the character after the one at `at` begins; the text's end at the most. */
static uint32_t after(const struct textarea *t, uint32_t at) {
    at += at < t->n ? 1u : 0u;
    while (at < t->n && continues(t->text[at])) {
        at++;
    }
    return at;
}

bool textarea_erase(struct textarea *t, bool forward) {
    uint32_t from = forward ? t->caret : before(t, t->caret), to = forward ? after(t, t->caret) : t->caret;
    if (from == to) {
        return false;
    }
    memmove(t->text + from, t->text + to, t->n - to + 1u);
    t->n -= to - from;
    t->caret = from;
    t->modified = true;
    return true;
}

uint32_t textarea_lines(const struct textarea *t) {
    uint32_t lines = 1;
    for (uint32_t i = 0; i < t->n; i++) {
        lines += t->text[i] == '\n' ? 1u : 0u;
    }
    return lines;
}

uint32_t textarea_line_at(const struct textarea *t, uint32_t line, uint32_t *bytes) {
    uint32_t at = 0, end;
    for (; line > 0 && at < t->n; at++) {
        line -= t->text[at] == '\n' ? 1u : 0u;
    }
    if (line > 0) {
        *bytes = 0;
        return t->n;
    }
    for (end = at; end < t->n && t->text[end] != '\n'; end++) {
    }
    *bytes = end - at;
    return at;
}

/* How many characters stand between two places of one line. */
static uint32_t characters(const struct textarea *t, uint32_t from, uint32_t to) {
    uint32_t count = 0;
    for (uint32_t i = from; i < to; i++) {
        count += continues(t->text[i]) ? 0u : 1u;
    }
    return count;
}

uint32_t textarea_caret_line(const struct textarea *t, uint32_t *column) {
    uint32_t line = 0, begins = 0;
    for (uint32_t i = 0; i < t->caret; i++) {
        if (t->text[i] == '\n') {
            line++;
            begins = i + 1u;
        }
    }
    *column = characters(t, begins, t->caret);
    return line;
}

void textarea_place(struct textarea *t, uint32_t line, uint32_t column) {
    uint32_t lines = textarea_lines(t), bytes, at;
    line = line >= lines ? lines - 1u : line;
    at = textarea_line_at(t, line, &bytes);
    t->caret = at;
    while (column > 0 && t->caret < at + bytes) {
        t->caret = after(t, t->caret);
        column--;
    }
}

void textarea_follow(struct textarea *t, uint32_t rows) {
    uint32_t column, line = textarea_caret_line(t, &column);
    rows = rows == 0 ? 1u : rows;
    if (line < t->top) {
        t->top = line;
    } else if (line >= t->top + rows) {
        t->top = line - rows + 1u;
    }
}

/* The caret moved by so many lines, keeping the column it wants. */
static enum textarea_change move_lines(struct textarea *t, int32_t by) {
    uint32_t column, line = textarea_caret_line(t, &column), was = t->caret;
    int64_t to = (int64_t)line + by;
    uint32_t last = textarea_lines(t) - 1u;
    t->column_wanted = t->column_wanted > column ? t->column_wanted : column;
    textarea_place(t, to < 0 ? 0u : to > (int64_t)last ? last : (uint32_t)to, t->column_wanted);
    return t->caret != was ? TEXTAREA_MOVED : TEXTAREA_AS_IT_WAS;
}

/* The caret put at the beginning or the end of its line. */
static enum textarea_change move_in_line(struct textarea *t, bool to_end) {
    uint32_t column, bytes, was = t->caret;
    uint32_t at = textarea_line_at(t, textarea_caret_line(t, &column), &bytes);
    t->caret = to_end ? at + bytes : at;
    return t->caret != was ? TEXTAREA_MOVED : TEXTAREA_AS_IT_WAS;
}

/* Return: a new line that begins with the spaces the line before began with. */
static enum textarea_change new_line(struct textarea *t) {
    char indent[64] = "\n";
    uint32_t column, bytes, n = 1;
    uint32_t at = textarea_line_at(t, textarea_caret_line(t, &column), &bytes);
    while (n < sizeof indent - 1u && at + n - 1u < t->caret && t->text[at + n - 1u] == ' ') {
        indent[n] = ' ';
        n++;
    }
    return textarea_insert(t, indent, n) ? TEXTAREA_CHANGED : TEXTAREA_AS_IT_WAS;
}

/* A key that moves the caret; TEXTAREA_CHANGED for a key that is none (the caller goes on to typing). */
static enum textarea_change moving_key(struct textarea *t, uint32_t keysym, uint32_t rows) {
    uint32_t was = t->caret;
    switch (keysym) {
    case KEY_LEFT:
    case KEY_RIGHT:
        t->caret = keysym == KEY_LEFT ? before(t, t->caret) : after(t, t->caret);
        return t->caret != was ? TEXTAREA_MOVED : TEXTAREA_AS_IT_WAS;
    case KEY_UP:
    case KEY_DOWN:
        return move_lines(t, keysym == KEY_UP ? -1 : 1);
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        return move_lines(t, keysym == KEY_PAGE_UP ? -(int32_t)rows : (int32_t)rows);
    case KEY_HOME:
    case KEY_END:
        return move_in_line(t, keysym == KEY_END);
    default:
        return TEXTAREA_CHANGED;
    }
}

/* A key that changes the text. */
static enum textarea_change typing_key(struct textarea *t, uint32_t keysym) {
    char typed[5];
    uint32_t n = keys_text(keysym, typed);
    if (keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER) {
        return new_line(t);
    }
    if (keysym == KEY_BACKSPACE || keysym == KEY_DELETE) {
        return textarea_erase(t, keysym == KEY_DELETE) ? TEXTAREA_CHANGED : TEXTAREA_AS_IT_WAS;
    }
    if (keysym == KEY_TAB) {
        return textarea_insert(t, TEXTAREA_TAB, (uint32_t)strlen(TEXTAREA_TAB)) ? TEXTAREA_CHANGED : TEXTAREA_AS_IT_WAS;
    }
    return n > 0 && textarea_insert(t, typed, n) ? TEXTAREA_CHANGED : TEXTAREA_AS_IT_WAS;
}

enum textarea_change textarea_key(struct textarea *t, uint32_t keysym, uint32_t rows) {
    bool vertical = keysym == KEY_UP || keysym == KEY_DOWN || keysym == KEY_PAGE_UP || keysym == KEY_PAGE_DOWN;
    enum textarea_change change = moving_key(t, keysym, rows);
    if (change == TEXTAREA_CHANGED) {
        change = typing_key(t, keysym);
    }
    if (!vertical) {
        t->column_wanted = 0;
    }
    textarea_follow(t, rows);
    return change;
}
