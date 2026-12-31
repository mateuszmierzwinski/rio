#include "shortcut.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

bool shortcut_is(const char *file_name) {
    size_t n = strlen(file_name), ending = sizeof SHORTCUT_ENDING - 1u;
    return n > ending && strcasecmp(file_name + n - ending, SHORTCUT_ENDING) == 0;
}

/* `n` bytes of `from` into `to` (room `room`), cut to fit, spaces and line
 * ends at either side left out. */
static void take_value(char *to, size_t room, const char *from, size_t n) {
    while (n != 0u && (*from == ' ' || *from == '\t')) {
        from++, n--;
    }
    while (n != 0u && (from[n - 1u] == ' ' || from[n - 1u] == '\t' || from[n - 1u] == '\r')) {
        n--;
    }
    n = n < room - 1u ? n : room - 1u;
    memcpy(to, from, n);
    to[n] = '\0';
}

/* Where the value of the line `line` (`n` bytes) goes when its key is one
 * of a shortcut's, and that value's room; NULL for any other line. */
static char *field_of(struct shortcut *s, const char *line, size_t n, size_t *room, size_t *key_length) {
    const struct {
        const char *key;
        char *to;
        size_t room;
    } fields[] = {{"Name=", s->name, sizeof s->name},
                  {"Target=", s->target, sizeof s->target},
                  {"Arguments=", s->arguments, sizeof s->arguments},
                  {"Icon=", s->icon, sizeof s->icon}};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        size_t k = strlen(fields[i].key);
        if (n >= k && strncasecmp(line, fields[i].key, k) == 0) {
            *room = fields[i].room, *key_length = k;
            return fields[i].to;
        }
    }
    return NULL;
}

/* The shortcut's name when its file gives none: the file's, without the ending. */
static void name_after_the_file(struct shortcut *s, const char *file_name) {
    size_t n = file_name != NULL ? strlen(file_name) : 0u;
    if (s->name[0] != '\0' || n == 0u) {
        return;
    }
    take_value(s->name, sizeof s->name, file_name, shortcut_is(file_name) ? n - (sizeof SHORTCUT_ENDING - 1u) : n);
}

bool shortcut_parse(const char *text, const char *file_name, struct shortcut *out) {
    memset(out, 0, sizeof *out);
    for (const char *line = text; line != NULL && *line != '\0';) {
        const char *end = strchr(line, '\n');
        size_t n = end != NULL ? (size_t)(end - line) : strlen(line), room = 0, key = 0;
        char *to = field_of(out, line, n, &room, &key);
        if (to != NULL) {
            take_value(to, room, line + key, n - key);
        }
        line = end != NULL ? end + 1 : NULL;
    }
    name_after_the_file(out, file_name);
    return out->target[0] != '\0';
}

uint32_t shortcut_text(const struct shortcut *s, char *out, uint32_t room) {
    int n = snprintf(out, room, "[Shortcut]\nName=%s\nTarget=%s\nArguments=%s\nIcon=%s\n", s->name, s->target,
                     s->arguments, s->icon);
    return n > 0 && (uint32_t)n < room ? (uint32_t)n : 0u;
}

/* One argument copied from `*from` to `*to`, the quotes around a quoted
 * part left out; both are moved past it. */
static void take_argument(const char **from, char **to) {
    bool quoted = false;
    const char *p = *from;
    for (; *p != '\0' && (quoted || *p != ' '); p++) {
        if (*p == '"') {
            quoted = !quoted;
        } else {
            *(*to)++ = *p;
        }
    }
    *(*to)++ = '\0';
    *from = p;
}

uint32_t shortcut_argv(const struct shortcut *s, char *parts, const char **argv) {
    const char *from = s->arguments;
    uint32_t n = 0;
    if (s->target[0] == '\0') {
        argv[0] = NULL;
        return 0;
    }
    argv[n++] = s->target;
    while (n <= SHORTCUT_ARGV) {
        while (*from == ' ') {
            from++;
        }
        if (*from == '\0') {
            break;
        }
        argv[n++] = parts; /* never longer than what it is copied from */
        take_argument(&from, &parts);
    }
    argv[n] = NULL;
    return n;
}

int shortcut_read(const char *path, struct shortcut *out) {
    char text[SHORTCUT_TEXT + 1u];
    const char *leaf = strrchr(path, '/');
    FILE *f = fopen(path, "r");
    size_t n = f != NULL ? fread(text, 1, sizeof text, f) : 0u;
    memset(out, 0, sizeof *out);
    if (f == NULL) {
        return -1;
    }
    fclose(f);
    if (n > SHORTCUT_TEXT) {
        return -1;
    }
    text[n] = '\0';
    return shortcut_parse(text, leaf != NULL ? leaf + 1 : path, out) ? 0 : -1;
}

int shortcut_write(const char *path, const struct shortcut *s) {
    char text[SHORTCUT_TEXT], beside[512];
    uint32_t n = shortcut_text(s, text, sizeof text);
    FILE *f;
    bool ok;
    if (n == 0u || snprintf(beside, sizeof beside, "%s.new", path) >= (int)sizeof beside) {
        return -1;
    }
    f = fopen(beside, "w");
    if (f == NULL) {
        return -1;
    }
    ok = fwrite(text, 1, n, f) == n;
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(beside, path) != 0) {
        (void)unlink(beside);
        return -1;
    }
    return 0;
}
