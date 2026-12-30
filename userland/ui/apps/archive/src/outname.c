#include "outname.h"

#include <stdio.h>
#include <string.h>

#include "kind.h"

/* Whether snprintf wrote all of what it was given into `room` bytes. */
static bool fitted(int made, size_t room) {
    return made >= 0 && (size_t)made < room;
}

bool out_absolute(const char *cwd, const char *path, char *out, size_t room) {
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    if (path[0] == '/') {
        return fitted(snprintf(out, room, "%s", path), room);
    }
    if (cwd == NULL || cwd[0] != '/') {
        return false;
    }
    return fitted(snprintf(out, room, "%s%s%s", cwd, cwd[1] == '\0' ? "" : "/", path), room);
}

bool out_split(const char *path, char *folder, size_t folder_room, char *name, size_t name_room) {
    size_t end = path != NULL ? strlen(path) : 0, start, folder_length;
    if (end == 0 || path[0] != '/') {
        return false;
    }
    while (end > 1 && path[end - 1u] == '/') {
        end--;
    }
    start = end;
    while (start > 0 && path[start - 1u] != '/') {
        start--;
    }
    folder_length = start > 1 ? start - 1u : 1u;
    while (folder_length > 1 && path[folder_length - 1u] == '/') {
        folder_length--;
    }
    if (end == start || end - start >= name_room || folder_length >= folder_room) {
        return false;
    }
    memcpy(name, path + start, end - start);
    name[end - start] = '\0';
    memcpy(folder, path, folder_length);
    folder[folder_length] = '\0';
    return strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

bool out_stem(const char *name, char *out, size_t room) {
    size_t length = strlen(name) - kind_suffix_length(name);
    return fitted(snprintf(out, room, "%.*s", (int)length, name), room);
}

bool out_unpacked(const char *name, char *out, size_t room) {
    size_t suffix = kind_packer_suffix_length(name);
    if (suffix == 0) {
        return fitted(snprintf(out, room, "%s.out", name), room);
    }
    return fitted(snprintf(out, room, "%.*s", (int)(strlen(name) - suffix), name), room);
}

bool out_part(const char *name, char *stem, size_t stem_room, char *suffix, size_t suffix_room) {
    const char *dot = strrchr(name, '.');
    size_t length = dot != NULL && dot != name ? (size_t)(dot - name) : strlen(name);
    return fitted(snprintf(stem, stem_room, "%.*s", (int)length, name), stem_room) &&
           fitted(snprintf(suffix, suffix_room, "%s", name + length), suffix_room);
}

bool out_numbered(const char *folder, const char *stem, const char *suffix, uint32_t number, char *out, size_t room) {
    const char *slash = strcmp(folder, "/") == 0 ? "" : "/";
    if (number == 0 || number > OUT_NUMBER_MAX || stem[0] == '\0') {
        return false;
    }
    if (number == 1) {
        return fitted(snprintf(out, room, "%s%s%s%s", folder, slash, stem, suffix), room);
    }
    return fitted(snprintf(out, room, "%s%s%s (%u)%s", folder, slash, stem, (unsigned)number, suffix), room);
}

bool out_same_folder(const char *const *paths, size_t count, char *folder, size_t room) {
    char other[OUT_PATH_MAX], name[OUT_NAME_MAX];
    if (count == 0 || !out_split(paths[0], folder, room, name, sizeof name)) {
        return false;
    }
    for (size_t i = 1; i < count; i++) {
        if (!out_split(paths[i], other, sizeof other, name, sizeof name) || strcmp(other, folder) != 0) {
            return false;
        }
    }
    return true;
}
