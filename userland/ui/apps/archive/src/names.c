#include "names.h"

#include <stdio.h>
#include <string.h>

void names_init(struct names *n) {
    n->have = 0, n->overlong = false, n->seen = 0, n->refused = false, n->unreadable = false;
    n->why = NAME_FINE, n->shown[0] = '\0';
}

static bool is_octal(char c) {
    return c >= '0' && c <= '7';
}

/* The byte an escape stands for and, in *taken, how many bytes after the backslash it used; -1 when it is no escape. */
static int escape_at(const char *at, size_t left, size_t *taken) {
    static const char letters[] = "abnrtv\\", bytes[] = "\a\b\n\r\t\v\\";
    const char *found = left >= 2 ? strchr(letters, at[1]) : NULL;
    if (found != NULL && at[1] != '\0') {
        *taken = 1;
        return (unsigned char)bytes[found - letters];
    }
    if (left >= 4 && is_octal(at[1]) && is_octal(at[2]) && is_octal(at[3])) {
        *taken = 3;
        return (at[1] - '0') * 64 + (at[2] - '0') * 8 + (at[3] - '0');
    }
    return -1;
}

bool names_unescape(const char *text, size_t length, char *out, size_t room) {
    size_t made = 0;
    for (size_t i = 0; i < length; i++) {
        size_t taken = 0;
        int byte = text[i] == '\\' ? escape_at(text + i, length - i, &taken) : (unsigned char)text[i];
        if (byte < 0) {
            byte = '\\';
        }
        if (byte == 0 || byte > 255 || made + 1u >= room) {
            return false;
        }
        out[made++] = (char)byte;
        i += taken;
    }
    if (room == 0) {
        return false;
    }
    out[made] = '\0';
    return true;
}

/* The name kept to be shown: its start, bytes that do not print as "?". */
static void remember(struct names *n, const char *name) {
    size_t i = 0;
    for (; name[i] != '\0' && i + 1u < NAMES_SHOWN; i++) {
        unsigned char c = (unsigned char)name[i];
        n->shown[i] = c < 0x20u || c == 0x7fu ? '?' : (char)c;
    }
    n->shown[i] = '\0';
}

/* The line gathered so far is a whole name: it is checked, and the first one refused is remembered. */
static void finish_line(struct names *n) {
    char name[NAMES_LINE_MAX + 1u];
    bool readable = !n->overlong && names_unescape(n->line, n->have, name, sizeof name);
    enum safe_name what = readable ? safe_name(name) : NAME_EMPTY;
    n->have = 0, n->overlong = false, n->seen++;
    if (n->refused || what == NAME_FINE) {
        return;
    }
    n->refused = true, n->unreadable = !readable, n->why = what;
    remember(n, readable ? name : "");
}

void names_feed(struct names *n, const char *bytes, size_t length) {
    for (size_t i = 0; i < length; i++) {
        if (bytes[i] == '\n') {
            finish_line(n);
        } else if (n->have >= NAMES_LINE_MAX) {
            n->overlong = true;
        } else {
            n->line[n->have++] = bytes[i];
        }
    }
}

void names_end(struct names *n) {
    if (n->have != 0 || n->overlong) {
        finish_line(n);
    }
}

void names_verdict(const struct names *n, char *out, size_t room) {
    if (!n->refused) {
        snprintf(out, room, "%s", "");
    } else if (n->unreadable) {
        snprintf(out, room, "Nothing was extracted: entry %u has a name too long to be checked.", (unsigned)n->seen);
    } else {
        snprintf(out, room, "Nothing was extracted: %s (\"%s\").", safe_name_words(n->why), n->shown);
    }
}
