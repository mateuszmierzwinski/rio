#include "settings.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "file.h"

#define FOLDER_RIGHTS 0700

/* A setting's name in the file, and where it lies in the struct. */
static const struct {
    const char *name;
    size_t at;
} known[] = {
    {"line_numbers", offsetof(struct settings, line_numbers)},
    {"word_wrap", offsetof(struct settings, word_wrap)},
    {"indent_with_spaces", offsetof(struct settings, indent_with_spaces)},
    {"markdown_preview", offsetof(struct settings, markdown_preview)},
};

#define KNOWN (sizeof known / sizeof known[0])

static bool *setting_at(struct settings *s, size_t i) {
    return (bool *)((char *)s + known[i].at);
}

struct settings settings_default(void) {
    return (struct settings){.line_numbers = true, .word_wrap = true};
}

/* Whether the `n` bytes are exactly the word. */
static bool is_word(const char *text, size_t n, const char *word) {
    return strlen(word) == n && memcmp(text, word, n) == 0;
}

/* One line, "name=on" or "name=off": the setting it names takes the value; any other line changes nothing. */
static void parse_line(struct settings *s, const char *line, size_t n) {
    const char *equals = memchr(line, '=', n);
    size_t name_n = equals != NULL ? (size_t)(equals - line) : 0, value_n = equals != NULL ? n - name_n - 1u : 0;
    bool on = equals != NULL && is_word(equals + 1, value_n, "on"), off = equals != NULL && is_word(equals + 1, value_n, "off");
    for (size_t i = 0; (on || off) && i < KNOWN; i++) {
        if (is_word(line, name_n, known[i].name)) {
            *setting_at(s, i) = on;
        }
    }
}

void settings_parse(struct settings *s, const char *text, size_t n) {
    size_t at = 0;
    n = n < SETTINGS_TEXT ? n : SETTINGS_TEXT;
    while (at < n) {
        const char *lf = memchr(text + at, '\n', n - at);
        size_t end = lf != NULL ? (size_t)(lf - text) : n;
        size_t trimmed = end > at && text[end - 1u] == '\r' ? end - 1u : end;
        parse_line(s, text + at, trimmed - at);
        at = end + 1u;
    }
}

size_t settings_format(const struct settings *s, char *out, size_t room) {
    struct settings copy = *s;
    size_t used = 0;
    if (room != 0) {
        out[0] = '\0';
    }
    for (size_t i = 0; i < KNOWN; i++) {
        int n = snprintf(used < room ? out + used : NULL, used < room ? room - used : 0, "%s=%s\n", known[i].name,
                         *setting_at(&copy, i) ? "on" : "off");
        used += n > 0 ? (size_t)n : 0;
    }
    return used;
}

bool settings_path(const char *home, char *path) {
    int n = snprintf(path, SETTINGS_PATH, "%s/.config/rio/notepad.conf", home);
    return n > 0 && (size_t)n < SETTINGS_PATH;
}

struct settings settings_load(const char *path) {
    struct settings s = settings_default();
    struct file_text t = {0};
    if (file_read(path, &t) == FILE_OK) {
        settings_parse(&s, t.text, t.n);
        free(t.text);
    }
    return s;
}

/* The folders above the file at `path` made, each when it is not there: every '/' after the first ends one. */
static void make_folders(const char *path) {
    char folder[SETTINGS_PATH];
    size_t n = strlen(path) < SETTINGS_PATH ? strlen(path) : 0;
    for (size_t i = 1; i < n; i++) {
        if (path[i] == '/') {
            memcpy(folder, path, i);
            folder[i] = '\0';
            (void)mkdir(folder, FOLDER_RIGHTS);
        }
    }
}

bool settings_save(const char *path, const struct settings *s) {
    char text[SETTINGS_TEXT];
    size_t n = settings_format(s, text, sizeof text);
    if (n >= sizeof text) {
        return false;
    }
    make_folders(path);
    return file_write(path, text, (uint32_t)n, ENDINGS_LF) == FILE_OK;
}
