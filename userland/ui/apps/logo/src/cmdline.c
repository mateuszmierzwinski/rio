#include "cmdline.h"

#include <stdio.h>
#include <string.h>

#include "keys.h"

static bool continues(char c) {
    return ((uint8_t)c & 0xc0u) == 0x80u;
}

void cmdline_set(struct cmdline *c, const char *text) {
    uint32_t n = 0;
    while (n < CMDLINE_BYTES - 1u && (uint8_t)text[n] >= 0x20u && text[n] != 0x7f) {
        n++;
    }
    while (n > 0 && continues(text[n])) {
        n--;
    }
    memcpy(c->text, text, n);
    c->text[n] = '\0';
    c->n = c->caret = n;
}

/* A character typed at the caret. */
static enum cmdline_change type(struct cmdline *c, const char *bytes, uint32_t n) {
    if (n == 0 || c->n + n >= CMDLINE_BYTES) {
        return CMDLINE_AS_IT_WAS;
    }
    memmove(c->text + c->caret + n, c->text + c->caret, c->n - c->caret + 1u);
    memcpy(c->text + c->caret, bytes, n);
    c->n += n, c->caret += n;
    return CMDLINE_CHANGED;
}

static uint32_t before(const struct cmdline *c, uint32_t at) {
    at -= at > 0 ? 1u : 0u;
    while (at > 0 && continues(c->text[at])) {
        at--;
    }
    return at;
}

static uint32_t after(const struct cmdline *c, uint32_t at) {
    at += at < c->n ? 1u : 0u;
    while (at < c->n && continues(c->text[at])) {
        at++;
    }
    return at;
}

static enum cmdline_change erase(struct cmdline *c, bool forward) {
    uint32_t from = forward ? c->caret : before(c, c->caret), to = forward ? after(c, c->caret) : c->caret;
    if (from == to) {
        return CMDLINE_AS_IT_WAS;
    }
    memmove(c->text + from, c->text + to, c->n - to + 1u);
    c->n -= to - from;
    c->caret = from;
    return CMDLINE_CHANGED;
}

static enum cmdline_change move_to(struct cmdline *c, uint32_t caret) {
    enum cmdline_change change = caret != c->caret ? CMDLINE_MOVED : CMDLINE_AS_IT_WAS;
    c->caret = caret;
    return change;
}

/* Up and Down: an older or a newer line shown; past the newest, the line that was being typed. */
static enum cmdline_change browse(struct cmdline *c, bool older) {
    uint32_t to = c->browsing > c->pasts ? c->pasts : c->browsing;
    if (older ? to == 0 : to >= c->pasts) {
        return CMDLINE_AS_IT_WAS;
    }
    if (to == c->pasts) {
        memcpy(c->draft, c->text, sizeof c->draft);
    }
    to = older ? to - 1u : to + 1u;
    cmdline_set(c, to == c->pasts ? c->draft : c->past[to]);
    c->browsing = to;
    return CMDLINE_CHANGED;
}

/* A key that edits nothing: the caret's, the history's, Return. CMDLINE_CHANGED for a key that is none of them. */
static enum cmdline_change steering_key(struct cmdline *c, uint32_t keysym) {
    switch (keysym) {
    case KEY_LEFT:
        return move_to(c, before(c, c->caret));
    case KEY_RIGHT:
        return move_to(c, after(c, c->caret));
    case KEY_HOME:
        return move_to(c, 0);
    case KEY_END:
        return move_to(c, c->n);
    case KEY_UP:
    case KEY_DOWN:
        return browse(c, keysym == KEY_UP);
    case KEY_RETURN:
    case KEY_KEYPAD_ENTER:
        return c->n > 0 ? CMDLINE_ENTERED : CMDLINE_AS_IT_WAS;
    default:
        return CMDLINE_CHANGED;
    }
}

enum cmdline_change cmdline_key(struct cmdline *c, uint32_t keysym) {
    char typed[5];
    enum cmdline_change change = steering_key(c, keysym);
    bool browsed = keysym == KEY_UP || keysym == KEY_DOWN;
    if (change != CMDLINE_CHANGED || browsed) {
        return change;
    }
    if (keysym == KEY_BACKSPACE || keysym == KEY_DELETE) {
        return erase(c, keysym == KEY_DELETE);
    }
    return type(c, typed, keys_text(keysym, typed));
}

/* A line remembered as the newest, the oldest forgotten when the history is full. */
static void remember(struct cmdline *c, const char *line) {
    if (c->pasts > 0 && strcmp(c->past[c->pasts - 1u], line) == 0) {
        return;
    }
    if (c->pasts == CMDLINE_PAST) {
        memmove(c->past[0], c->past[1], sizeof c->past[0] * (CMDLINE_PAST - 1u));
        c->pasts--;
    }
    snprintf(c->past[c->pasts++], CMDLINE_BYTES, "%s", line);
}

void cmdline_take(struct cmdline *c, char *out) {
    memcpy(out, c->text, CMDLINE_BYTES);
    out[CMDLINE_BYTES - 1u] = '\0';
    if (c->n > 0) {
        remember(c, out);
    }
    c->text[0] = c->draft[0] = '\0';
    c->n = c->caret = 0;
    c->browsing = c->pasts;
}
