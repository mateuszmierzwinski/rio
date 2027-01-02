#include "core/filecache.h"

#include <stddef.h>

struct filecache_entry *filecache_find(struct filecache *c, uint64_t volume, uint64_t ino) {
    for (uint32_t i = 0; i < c->top; i++) {
        struct filecache_entry *e = &c->entries[i];
        if ((e->state == FILECACHE_LOADING || e->state == FILECACHE_READY) && e->ino == ino &&
            e->volume == volume) {
            return e;
        }
    }
    return NULL;
}

struct filecache_entry *filecache_begin(struct filecache *c, uint64_t volume, uint64_t ino) {
    for (uint32_t i = 0; i < FILECACHE_ENTRIES; i++) {
        struct filecache_entry *e = &c->entries[i];
        if (e->state == FILECACHE_FREE) {
            *e = (struct filecache_entry){.volume = volume, .ino = ino, .holds = 1,
                                          .stamp = ++c->clock, .state = FILECACHE_LOADING};
            c->top = i + 1u > c->top ? i + 1u : c->top;
            c->misses++;
            return e;
        }
    }
    return NULL;
}

void filecache_ready(struct filecache *c, struct filecache_entry *e, const uint8_t *bytes, uint32_t size) {
    e->bytes = bytes;
    e->size = size;
    e->state = e->state == FILECACHE_LOADING ? FILECACHE_READY : FILECACHE_STALE;
    c->bytes += size;
}

void filecache_fail(struct filecache *c, struct filecache_entry *e) {
    (void)c;
    *e = (struct filecache_entry){0};
}

void filecache_hold(struct filecache *c, struct filecache_entry *e) {
    if (e->holds == 0) {
        c->idle_bytes -= e->size;
    }
    e->holds++;
    e->stamp = ++c->clock;
    c->hits++;
}

struct filecache_entry *filecache_of(struct filecache *c, const uint8_t *bytes) {
    for (uint32_t i = 0; bytes != NULL && i < c->top; i++) {
        struct filecache_entry *e = &c->entries[i];
        if ((e->state == FILECACHE_READY || e->state == FILECACHE_STALE) && e->bytes == bytes) {
            return e;
        }
    }
    return NULL;
}

/* Frees an entry nobody holds and says which bytes were its, and how many. */
static const uint8_t *let_go(struct filecache *c, struct filecache_entry *e, uint32_t *size) {
    const uint8_t *bytes = e->bytes;
    *size = e->size;
    c->bytes -= e->size;
    *e = (struct filecache_entry){0};
    return bytes;
}

const uint8_t *filecache_release(struct filecache *c, struct filecache_entry *e, uint32_t *size) {
    if (e->holds == 0) {
        return NULL;
    }
    e->holds--;
    e->stamp = ++c->clock;
    if (e->holds != 0) {
        return NULL;
    }
    if (e->state == FILECACHE_STALE) {
        return let_go(c, e, size);
    }
    c->idle_bytes += e->size;
    return NULL;
}

const uint8_t *filecache_forget(struct filecache *c, uint64_t volume, uint64_t ino, uint32_t *size) {
    struct filecache_entry *e = filecache_find(c, volume, ino);
    if (e == NULL) {
        return NULL;
    }
    c->forgotten++;
    if (e->state == FILECACHE_READY && e->holds == 0) {
        c->idle_bytes -= e->size;
        return let_go(c, e, size);
    }
    e->state = FILECACHE_STALE;
    return NULL;
}

const uint8_t *filecache_evict(struct filecache *c, uint32_t *size) {
    struct filecache_entry *oldest = NULL;
    for (uint32_t i = 0; i < FILECACHE_ENTRIES; i++) {
        struct filecache_entry *e = &c->entries[i];
        if (e->state == FILECACHE_READY && e->holds == 0 && (oldest == NULL || e->stamp < oldest->stamp)) {
            oldest = e;
        }
    }
    if (oldest == NULL) {
        return NULL;
    }
    c->idle_bytes -= oldest->size;
    c->evictions++;
    return let_go(c, oldest, size);
}
