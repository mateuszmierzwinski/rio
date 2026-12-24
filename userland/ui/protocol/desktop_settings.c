#include "desktop_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

struct desktop_settings desktop_settings_defaults(void) {
    return (struct desktop_settings){.clock12 = false, .veil = DESKTOP_VEIL_DEFAULT, .wallpaper = "", .theme = ""};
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

/* A wallpaper's path as the file may name it: whole (from /), short enough,
 * and plain text (no control byte: a path is shown and logged). An empty
 * value means the desktop's own. Anything else leaves s as it was. */
static void take_wallpaper(struct desktop_settings *s, const char *value, size_t n) {
    if (n >= DESKTOP_WALLPAPER_PATH || (n != 0 && value[0] != '/')) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        if ((unsigned char)value[i] < 0x20u || value[i] == 0x7f) {
            return;
        }
    }
    memcpy(s->wallpaper, value, n);
    s->wallpaper[n] = '\0';
}

/* A live theme's word as the file may give it: lowercase letters, short
 * enough; empty for none. Anything else leaves s as it was. */
static void take_theme(struct desktop_settings *s, const char *value, size_t n) {
    if (n >= DESKTOP_THEME_WORD) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        if (value[i] < 'a' || value[i] > 'z') {
            return;
        }
    }
    memcpy(s->theme, value, n);
    s->theme[n] = '\0';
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
    } else if (key == 9 && memcmp(line, "wallpaper", 9) == 0) {
        take_wallpaper(s, eq + 1, n - key - 1u);
    } else if (key == 5 && memcmp(line, "theme", 5) == 0) {
        take_theme(s, eq + 1, n - key - 1u);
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
    int n = snprintf(out, DESKTOP_SETTINGS_BYTES, "clock=%d\nveil=%d\nwallpaper=%.*s\ntheme=%.*s\n",
                     s->clock12 ? 12 : 24, (int)s->veil, (int)(DESKTOP_WALLPAPER_PATH - 1u), s->wallpaper,
                     (int)(DESKTOP_THEME_WORD - 1u), s->theme);
    return n > 0 ? (size_t)n : 0;
}

void desktop_zone_reload(void) {
    /* either spelling means /etc/localtime; the library reads the file again only when the spelling changes */
    if (getenv("TZ") != NULL) {
        (void)unsetenv("TZ");
    } else {
        (void)setenv("TZ", ":/etc/localtime", 1);
    }
    tzset();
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
