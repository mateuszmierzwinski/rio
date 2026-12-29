#include "core/sensorlist.h"

#include <stdbool.h>
#include <stddef.h>

#include "lib/kfmt.h"

static bool same(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

static void copy(char *to, uint32_t room, const char *from) {
    uint32_t n = 0;
    for (; from[n] != '\0' && n + 1u < room; n++) {
        to[n] = from[n];
    }
    to[n] = '\0';
}

/* The sensor `name`, added when it is new; NULL when it is new and the list is full. */
static struct sensorlist_entry *entry_of(struct sensorlist *l, const char *name, const char *what, int32_t first) {
    struct sensorlist_entry *e;
    for (uint32_t i = 0; i < l->count; i++) {
        if (same(l->entry[i].name, name)) {
            return &l->entry[i];
        }
    }
    if (l->count == SENSORLIST_MAX) {
        return NULL;
    }
    e = &l->entry[l->count++];
    copy(e->name, sizeof e->name, name);
    copy(e->what, sizeof e->what, what);
    e->now = e->lowest = e->highest = first;
    return e;
}

void sensorlist_take(struct sensorlist *l, const char *name, const char *what, int32_t mdeg) {
    struct sensorlist_entry *e = entry_of(l, name, what, mdeg);
    if (e == NULL) {
        return;
    }
    e->now = mdeg;
    e->lowest = mdeg < e->lowest ? mdeg : e->lowest;
    e->highest = mdeg > e->highest ? mdeg : e->highest;
}

void sensorlist_set(struct sensorlist *l, const char *name, const char *what, int32_t now, int32_t lowest,
                    int32_t highest) {
    struct sensorlist_entry *e = entry_of(l, name, what, now);
    if (e != NULL) {
        e->now = now, e->lowest = lowest, e->highest = highest;
    }
}

uint32_t sensorlist_text(const struct sensorlist *l, char *out, uint32_t room) {
    uint32_t at = 0;
    if (room == 0) {
        return 0;
    }
    out[0] = '\0';
    for (uint32_t i = 0; i < l->count; i++) {
        const struct sensorlist_entry *e = &l->entry[i];
        size_t n = kfmt_snprintf(out + at, room - at, "%s %d %d %d %s\n", e->name, e->now, e->lowest, e->highest, e->what);
        if (n >= room - at) {
            out[at] = '\0';
            break;
        }
        at += (uint32_t)n;
    }
    return at;
}
