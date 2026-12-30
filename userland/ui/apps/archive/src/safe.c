#include "safe.h"

#include <string.h>

static bool parts(char c) {
    return c == '/' || c == '\\';
}

static bool is_a_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* "C:" at the front: a Windows drive. */
static bool has_a_drive(const char *path) {
    return is_a_letter(path[0]) && path[1] == ':';
}

/* The length of the part of the path that starts at `at`. */
static size_t part_length(const char *at) {
    size_t n = 0;
    while (at[n] != '\0' && !parts(at[n])) {
        n++;
    }
    return n;
}

static bool is_dot_dot(const char *part, size_t length) {
    return length == 2 && part[0] == '.' && part[1] == '.';
}

/* Whether any part of the path is "..". */
static bool has_dot_dot(const char *path) {
    while (*path != '\0') {
        size_t n = part_length(path);
        if (is_dot_dot(path, n)) {
            return true;
        }
        path += n + (path[n] != '\0' ? 1u : 0u);
    }
    return false;
}

enum safe_name safe_name(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return NAME_EMPTY;
    }
    if (name[0] == '/') {
        return NAME_ABSOLUTE;
    }
    if (name[0] == '\\' || has_a_drive(name)) {
        return NAME_WINDOWS;
    }
    return has_dot_dot(name) ? NAME_CLIMBS : NAME_FINE;
}

const char *safe_name_words(enum safe_name what) {
    static const char *const words[NAME_KINDS] = {
        [NAME_FINE] = "",
        [NAME_EMPTY] = "an entry has no name",
        [NAME_ABSOLUTE] = "a name starts at the root of the disk",
        [NAME_CLIMBS] = "a name climbs out of the folder with \"..\"",
        [NAME_WINDOWS] = "a Windows name starts at a drive or its root",
    };
    return (unsigned)what < NAME_KINDS ? words[what] : words[NAME_EMPTY];
}

/* How many folders deep the path's last part stands: 0 for "a", 2 for "x/y/a". "." parts and doubled slashes count nothing. */
static int32_t depth_of(const char *name) {
    int32_t depth = 0;
    while (*name != '\0') {
        size_t n = part_length(name);
        if (name[n] == '\0') {
            break;
        }
        depth += n != 0 && !(n == 1 && name[0] == '.') ? 1 : 0;
        name += n + 1u;
    }
    return depth;
}

bool safe_link(const char *name, const char *target) {
    int32_t depth;
    if (name == NULL || target == NULL || target[0] == '\0' || parts(target[0]) || has_a_drive(target)) {
        return false;
    }
    depth = depth_of(name);
    while (*target != '\0') {
        size_t n = part_length(target);
        if (is_dot_dot(target, n)) {
            depth--;
        } else if (n != 0 && !(n == 1 && target[0] == '.')) {
            depth++;
        }
        if (depth < 0) {
            return false;
        }
        target += n + (target[n] != '\0' ? 1u : 0u);
    }
    return true;
}

enum safe_bomb safe_bomb(uint64_t unpacked, uint64_t packed, uint64_t free_bytes) {
    bool past_ratio = packed > UINT64_MAX / SAFE_RATIO ? false : unpacked > packed * SAFE_RATIO;
    if (unpacked > free_bytes) {
        return BOMB_NO_ROOM;
    }
    return past_ratio && unpacked > SAFE_RATIO_FLOOR ? BOMB_RATIO : BOMB_NONE;
}
