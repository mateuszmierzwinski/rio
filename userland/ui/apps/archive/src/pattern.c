#include "pattern.h"

#include <string.h>

#define SPECIAL "*?[]\\^$"

/* `name` between `before` and `after`, a backslash put before each byte a pattern reads as more than itself. */
static bool escaped(const char *before, const char *name, const char *after, char *out, size_t room) {
    size_t made = strlen(before), tail = strlen(after);
    if (name == NULL || name[0] == '\0' || made + tail + 1u > room) {
        return false;
    }
    memcpy(out, before, made);
    for (const char *c = name; *c != '\0'; c++) {
        bool special = strchr(SPECIAL, *c) != NULL;
        if (made + (special ? 2u : 1u) + tail + 1u > room) {
            return false;
        }
        if (special) {
            out[made++] = '\\';
        }
        out[made++] = *c;
    }
    memcpy(out + made, after, tail + 1u);
    return true;
}

bool pattern_exactly(const char *name, char *out, size_t room) {
    return escaped("^", name, "$", out, room);
}

bool pattern_with_inside(const char *name, char *out, size_t room) {
    return escaped("./", name, "", out, room);
}
