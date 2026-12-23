#include "desktop_settings.h"

#include <stdio.h>
#include <string.h>

struct desktop_settings desktop_settings_defaults(void) {
    return (struct desktop_settings){.clock12 = false, .veil = DESKTOP_VEIL_DEFAULT};
}

/* A whole decimal number of at most 4 digits in [text, text + n), or -1. */
static int32_t number(const char *text, size_t n) {
    int32_t v = 0;
    if (n == 0 || n > 4) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return -1;
        }
        v = v * 10 + (text[i] - '0');
    }
    return v;
}

/* One line `key=value` (no newline) applied to s, if it is one it knows. */
static void apply(struct desktop_settings *s, const char *line, size_t n) {
    const char *eq = memchr(line, '=', n);
    size_t key = eq != NULL ? (size_t)(eq - line) : 0;
    int32_t v = eq != NULL ? number(eq + 1, n - key - 1u) : -1;
    if (key == 5 && memcmp(line, "clock", 5) == 0 && (v == 12 || v == 24)) {
        s->clock12 = v == 12;
    } else if (key == 4 && memcmp(line, "veil", 4) == 0 && v >= DESKTOP_VEIL_MIN && v <= DESKTOP_VEIL_MAX) {
        s->veil = v;
    }
}

struct desktop_settings desktop_settings_parse(const char *text, size_t n) {
    struct desktop_settings s = desktop_settings_defaults();
    size_t from = 0;
    n = n > DESKTOP_SETTINGS_BYTES ? DESKTOP_SETTINGS_BYTES : n;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || text[i] == '\n') {
            apply(&s, text + from, i - from);
            from = i + 1u;
        }
    }
    return s;
}

size_t desktop_settings_format(const struct desktop_settings *s, char *out) {
    int n = snprintf(out, DESKTOP_SETTINGS_BYTES, "clock=%d\nveil=%d\n", s->clock12 ? 12 : 24, (int)s->veil);
    return n > 0 ? (size_t)n : 0;
}

/* Whether text[0..n) is exactly `word`, alone or followed by a newline. */
static bool is_word(const char *text, size_t n, const char *word) {
    size_t len = strlen(word);
    return n >= len && memcmp(text, word, len) == 0 && (n == len || text[len] == '\n');
}

enum desktop_leaving desktop_leaving_parse(const char *text, size_t n) {
    if (is_word(text, n, "restart")) {
        return DESKTOP_RESTARTING;
    }
    return is_word(text, n, "poweroff") ? DESKTOP_SHUTTING_DOWN : DESKTOP_STAYING;
}
