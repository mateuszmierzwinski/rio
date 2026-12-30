#include "names.h"

#include <stdio.h>
#include <string.h>

#define APPLICATION "Notepad"
#define BEFORE_APPLICATION " - "

const char *names_leaf(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

/* How many of a name's first bytes are shown when only `room` fit: whole characters. */
static size_t whole_characters(const char *name, size_t room) {
    size_t n = strlen(name) < room ? strlen(name) : room;
    while (n > 0 && n < strlen(name) && ((unsigned char)name[n] & 0xc0u) == 0x80u) {
        n--;
    }
    return n;
}

void names_title(const char *path, bool modified, char title[NAMES_TITLE]) {
    const char *name = path[0] != '\0' ? names_leaf(path) : NAMES_UNTITLED;
    size_t room = NAMES_TITLE - sizeof BEFORE_APPLICATION APPLICATION - 1u; /* the name's and the mark's */
    bool cut = strlen(name) > room;
    size_t shown = whole_characters(name, cut ? room - 3u : room);
    if (path[0] == '\0' && !modified) {
        snprintf(title, NAMES_TITLE, "%s", APPLICATION);
        return;
    }
    snprintf(title, NAMES_TITLE, "%.*s%s%s%s", (int)shown, name, cut ? "..." : "", modified ? "*" : "", BEFORE_APPLICATION APPLICATION);
}

void names_folder(const char *path, const char *otherwise, char *folder) {
    const char *slash = strrchr(path, '/');
    size_t n = slash != NULL ? (size_t)(slash - path) : 0;
    if (slash == NULL || n >= NAMES_PATH) {
        snprintf(folder, NAMES_PATH, "%s", otherwise);
    } else {
        snprintf(folder, NAMES_PATH, "%.*s", (int)(n != 0 ? n : 1u), path);
    }
}

bool names_temporary(const char *path, unsigned number, char *out) {
    const char *leaf = names_leaf(path);
    int n = snprintf(out, NAMES_PATH, "%.*s.%s.%u.rio-edit", (int)(leaf - path), path, leaf, number);
    return n > 0 && (size_t)n < NAMES_PATH;
}
