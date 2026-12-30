#include "entries.h"

#include <stdlib.h>
#include <string.h>

#define FIRST_ROOM 64u
#define FIRST_TEXT 4096u

void entries_init(struct entries *list) {
    memset(list, 0, sizeof *list);
}

void entries_free(struct entries *list) {
    free(list->e);
    free(list->text);
    entries_init(list);
}

/* Room for `bytes` more of text. False when the bound or the memory says no. */
static bool text_room(struct entries *list, size_t bytes) {
    size_t want = list->used + bytes, room = list->room != 0 ? list->room : FIRST_TEXT;
    char *grown;
    if (want > ENTRIES_TEXT_MAX) {
        return false;
    }
    if (want <= list->room) {
        return true;
    }
    while (room < want) {
        room *= 2u;
    }
    grown = realloc(list->text, room);
    if (grown == NULL) {
        return false;
    }
    if (list->used == 0) {
        grown[0] = '\0';
        list->used = 1; /* offset 0 is the empty text: "no link" */
    }
    list->text = grown, list->room = room;
    return true;
}

/* Room for one more entry in the array, which doubles up to the bound. */
static bool entry_room(struct entries *list) {
    uint32_t held = list->held != 0 ? list->held * 2u : FIRST_ROOM;
    struct entry *grown;
    if (list->n >= ENTRIES_MAX) {
        return false;
    }
    if (list->n < list->held) {
        return true;
    }
    grown = realloc(list->e, (size_t)held * sizeof *grown);
    if (grown == NULL) {
        return false;
    }
    list->e = grown, list->held = held;
    return true;
}

/* The text copied to the end of the block; where it starts. The room must be there. */
static uint32_t keep_text(struct entries *list, const char *text, size_t length) {
    uint32_t at = (uint32_t)list->used;
    memcpy(list->text + at, text, length + 1u);
    list->used += length + 1u;
    return at;
}

static void count_size(struct entries *list, uint64_t size) {
    list->unpacked = size > UINT64_MAX - list->unpacked ? UINT64_MAX : list->unpacked + size;
}

bool entries_add(struct entries *list, const struct entry_fields *fields) {
    size_t name = fields->name != NULL ? strlen(fields->name) : 0, link = fields->link != NULL ? strlen(fields->link) : 0;
    struct entry *e;
    if (name == 0 || name >= ENTRY_NAME_MAX || link >= ENTRY_NAME_MAX) {
        return false;
    }
    count_size(list, fields->size);
    if (!entry_room(list) || !text_room(list, name + link + 3u)) {
        list->more += list->more < UINT32_MAX ? 1u : 0u;
        return false;
    }
    e = &list->e[list->n++];
    e->name = keep_text(list, fields->name, name);
    e->link = link != 0 ? keep_text(list, fields->link, link) : 0;
    e->size = fields->size, e->time = fields->time, e->type = (uint8_t)fields->type;
    return true;
}

const char *entries_name(const struct entries *list, uint32_t i) {
    return i < list->n ? list->text + list->e[i].name : "";
}

const char *entries_link(const struct entries *list, uint32_t i) {
    return i < list->n && list->e[i].link != 0 ? list->text + list->e[i].link : "";
}

uint64_t entries_total(const struct entries *list) {
    return (uint64_t)list->n + list->more;
}
