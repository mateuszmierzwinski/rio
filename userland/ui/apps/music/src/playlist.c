#include "playlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── the shuffle ───────────────────────────────────────────────────────── */

/* The generator's next number (xorshift32: never 0 from a seed that is not). */
static uint32_t next_random(struct playlist *p) {
    uint32_t x = p->random;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    p->random = x;
    return x;
}

static void swap_turns(struct playlist *p, uint32_t a, uint32_t b) {
    uint16_t kept = p->order[a];
    p->order[a] = p->order[b], p->order[b] = kept;
}

/* The place of entry `index` in the dealt order. */
static uint32_t turn_of(const struct playlist *p, uint32_t index) {
    uint32_t t = 0;
    while (t < p->count && p->order[t] != index) {
        t++;
    }
    return t;
}

/* A new order of every entry (Fisher and Yates'), `first` taking the first
 * turn when it names an entry. */
static void deal(struct playlist *p, int32_t first) {
    for (uint32_t i = 0; i < p->count; i++) {
        p->order[i] = (uint16_t)i;
    }
    for (uint32_t i = p->count; i > 1u; i--) {
        swap_turns(p, i - 1u, next_random(p) % i);
    }
    if (first >= 0 && (uint32_t)first < p->count) {
        swap_turns(p, 0, turn_of(p, (uint32_t)first));
    }
    p->turn = 0;
}

/* The newest entry given a turn somewhere after the current one's, so that
 * it is still played in this round. */
static void give_the_newest_a_turn(struct playlist *p) {
    uint32_t newest = p->count - 1u, after = p->current == PLAYLIST_NONE ? 0 : p->turn + 1u;
    p->order[newest] = (uint16_t)newest;
    if (after < newest) {
        swap_turns(p, newest, after + next_random(p) % (p->count - after));
    }
}

/* Entry `index` is gone: its turn is closed up, and the entries after it
 * are known by one less. */
static void take_its_turn_away(struct playlist *p, uint32_t index) {
    uint32_t gone = turn_of(p, index);
    memmove(&p->order[gone], &p->order[gone + 1u], (p->count - gone - 1u) * sizeof p->order[0]);
    for (uint32_t t = 0; t + 1u < p->count; t++) {
        p->order[t] = (uint16_t)(p->order[t] > index ? p->order[t] - 1u : p->order[t]);
    }
    p->turn = gone < p->turn ? p->turn - 1u : p->turn;
}

/* ── the list ──────────────────────────────────────────────────────────── */

void playlist_init(struct playlist *p, uint32_t seed) {
    memset(p, 0, sizeof *p);
    p->current = PLAYLIST_NONE;
    p->random = seed != 0 ? seed : 1u;
}

void playlist_clear(struct playlist *p) {
    for (uint32_t i = 0; i < p->count; i++) {
        free(p->entry[i].path);
    }
    p->count = 0, p->turn = 0, p->current = PLAYLIST_NONE;
}

bool playlist_add(struct playlist *p, const char *path) {
    size_t bytes = path != NULL ? strnlen(path, PLAYLIST_PATH) : 0;
    char *kept = bytes != 0 && bytes < PLAYLIST_PATH && p->count < PLAYLIST_MAX ? malloc(bytes + 1u) : NULL;
    if (kept == NULL) {
        return false;
    }
    memcpy(kept, path, bytes + 1u);
    p->entry[p->count++] = (struct playlist_entry){.path = kept, .duration_ms = PLAYLIST_UNMEASURED};
    give_the_newest_a_turn(p);
    return true;
}

/* Where the current entry is after entry `index` went: nowhere when it was the one. */
static int32_t current_without(int32_t current, uint32_t index) {
    if (current == (int32_t)index) {
        return PLAYLIST_NONE;
    }
    return current > (int32_t)index ? current - 1 : current;
}

bool playlist_remove(struct playlist *p, uint32_t index) {
    if (index >= p->count) {
        return false;
    }
    free(p->entry[index].path);
    take_its_turn_away(p, index);
    memmove(&p->entry[index], &p->entry[index + 1u], (p->count - index - 1u) * sizeof p->entry[0]);
    p->count--;
    p->current = current_without(p->current, index);
    return true;
}

/* Where entry `index` is after `from` was put at `to`. */
static uint32_t moved(uint32_t index, uint32_t from, uint32_t to) {
    if (index == from) {
        return to;
    }
    if (from < to && index > from && index <= to) {
        return index - 1u;
    }
    return to < from && index >= to && index < from ? index + 1u : index;
}

bool playlist_move(struct playlist *p, uint32_t from, uint32_t to) {
    struct playlist_entry carried;
    if (from >= p->count || to >= p->count) {
        return false;
    }
    carried = p->entry[from];
    if (from < to) {
        memmove(&p->entry[from], &p->entry[from + 1u], (to - from) * sizeof carried);
    } else {
        memmove(&p->entry[to + 1u], &p->entry[to], (from - to) * sizeof carried);
    }
    p->entry[to] = carried;
    for (uint32_t t = 0; t < p->count; t++) {
        p->order[t] = (uint16_t)moved(p->order[t], from, to);
    }
    p->current = p->current == PLAYLIST_NONE ? PLAYLIST_NONE : (int32_t)moved((uint32_t)p->current, from, to);
    return true;
}

bool playlist_set_current(struct playlist *p, uint32_t index) {
    if (index >= p->count) {
        return false;
    }
    p->current = (int32_t)index;
    p->turn = turn_of(p, index);
    return true;
}

/* The next of the dealt order, or of a new deal when this one is through and the list repeats. */
static int32_t next_shuffled(struct playlist *p) {
    if (p->current == PLAYLIST_NONE) {
        p->turn = 0;
    } else if (p->turn + 1u < p->count) {
        p->turn++;
    } else if (p->repeat) {
        deal(p, PLAYLIST_NONE);
    } else {
        return PLAYLIST_NONE;
    }
    return p->current = p->order[p->turn];
}

/* The next in order, the first after the last when the list repeats. */
static int32_t next_in_order(struct playlist *p) {
    if (p->current == PLAYLIST_NONE || (uint32_t)p->current + 1u < p->count) {
        return p->current = p->current == PLAYLIST_NONE ? 0 : p->current + 1;
    }
    return p->repeat ? (p->current = 0) : PLAYLIST_NONE;
}

int32_t playlist_next(struct playlist *p) {
    if (p->count == 0) {
        return PLAYLIST_NONE;
    }
    return p->shuffle ? next_shuffled(p) : next_in_order(p);
}

int32_t playlist_previous(struct playlist *p) {
    if (p->count == 0 || p->current == PLAYLIST_NONE) {
        return PLAYLIST_NONE;
    }
    if (p->shuffle) {
        p->turn = p->turn > 0 ? p->turn - 1u : 0;
        return p->current = p->order[p->turn];
    }
    if (p->current > 0) {
        return --p->current;
    }
    return p->repeat ? (p->current = (int32_t)p->count - 1) : p->current;
}

void playlist_set_shuffle(struct playlist *p, bool shuffle) {
    p->shuffle = shuffle;
    if (shuffle) {
        deal(p, p->current);
    }
}

void playlist_set_duration(struct playlist *p, const char *path, int64_t duration_ms) {
    for (uint32_t i = 0; i < p->count; i++) {
        if (strcmp(p->entry[i].path, path) == 0) {
            p->entry[i].duration_ms = duration_ms;
        }
    }
}

int32_t playlist_first_unmeasured(const struct playlist *p) {
    for (uint32_t i = 0; i < p->count; i++) {
        if (p->entry[i].duration_ms == PLAYLIST_UNMEASURED) {
            return (int32_t)i;
        }
    }
    return PLAYLIST_NONE;
}

/* ── .m3u ──────────────────────────────────────────────────────────────── */

bool playlist_resolve(const char *dir, const char *line, char out[PLAYLIST_PATH]) {
    int n = line[0] == '/' || dir == NULL || dir[0] == '\0' ? snprintf(out, PLAYLIST_PATH, "%s", line)
                                                            : snprintf(out, PLAYLIST_PATH, "%s/%s", dir, line);
    return n > 0 && (size_t)n < PLAYLIST_PATH;
}

static bool is_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

/* One line (its `n` bytes, without the line's end) added when it is a path. */
static bool add_a_line(struct playlist *p, const char *line, size_t n, const char *dir) {
    char text[PLAYLIST_PATH], path[PLAYLIST_PATH];
    while (n > 0 && is_blank(line[0])) {
        line++, n--;
    }
    while (n > 0 && is_blank(line[n - 1u])) {
        n--;
    }
    if (n == 0 || n >= PLAYLIST_PATH || line[0] == '#' || memchr(line, '\0', n) != NULL) {
        return false;
    }
    memcpy(text, line, n);
    text[n] = '\0';
    return playlist_resolve(dir, text, path) && playlist_add(p, path);
}

/* How many bytes of a UTF-8 byte-order mark the text begins with: 3 or 0. */
static size_t mark_bytes(const char *bytes, size_t n) {
    return n >= 3u && memcmp(bytes, "\xef\xbb\xbf", 3) == 0 ? 3u : 0;
}

uint32_t playlist_parse_m3u(struct playlist *p, const char *bytes, size_t n, const char *dir) {
    uint32_t added = 0;
    size_t at = bytes != NULL ? mark_bytes(bytes, n) : n;
    while (at < n && p->count < PLAYLIST_MAX) {
        const char *end = memchr(bytes + at, '\n', n - at);
        size_t length = end != NULL ? (size_t)(end - (bytes + at)) : n - at;
        added += add_a_line(p, bytes + at, length, dir) ? 1u : 0u;
        at += length + 1u;
    }
    return added;
}

/* Whether a path can be a line of the file: one with a line's end in it,
 * or one that would read back as a comment, cannot. */
static bool fits_a_line(const char *path) {
    return strpbrk(path, "\r\n") == NULL && path[0] != '#';
}

size_t playlist_write_m3u(const struct playlist *p, char *out, size_t room) {
    size_t needed = 0;
    if (room != 0) {
        out[0] = '\0';
    }
    for (uint32_t i = 0; i < p->count; i++) {
        bool space = needed < room;
        int n = fits_a_line(p->entry[i].path) ? snprintf(space ? out + needed : NULL, space ? room - needed : 0, "%s\n", p->entry[i].path) : 0;
        needed += n > 0 ? (size_t)n : 0;
    }
    return needed;
}
