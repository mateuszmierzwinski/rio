#include "tracks.h"

#include <stdio.h>

void tracks_clear(struct tracks *t) {
    t->count = 0;
}

bool tracks_add(struct tracks *t, int32_t id, const char *name) {
    if (t->count >= TRACKS_MAX) {
        return false;
    }
    t->id[t->count] = id;
    if (name != NULL && name[0] != '\0') {
        snprintf(t->name[t->count], TRACKS_NAME, "%s", name);
    } else {
        snprintf(t->name[t->count], TRACKS_NAME, "Track %d", (int)id);
    }
    t->count++;
    return true;
}

int32_t tracks_id_at(const struct tracks *t, uint32_t index) {
    return index < t->count ? t->id[index] : TRACKS_NONE;
}
