/* area — see area.h. */
#include "core/area.h"

#include <stddef.h>

#include "core/errno.h"

/* Work between two breaths: 64 pages are zeroed in about 100 us, and 256 KiB
 * flushed in about 320, on the board. */
#define BREATHE_PAGES 64u
#define DROPS_BETWEEN_BREATHS 16u /* areas given back between two looks at who waits for the lock */

static struct area_ports port;
static struct area *all;
static struct area_stats stats;

void area_init(const struct area_ports *ports) {
    port = *ports;
}

static phys_t phys_of(const struct area *a, uint32_t page) {
    return (phys_t)a->frame[page] * AREA_PAGE;
}

/* How many pages from `page` on lie together in memory. */
static uint32_t run_at(const struct area *a, uint32_t page) {
    uint32_t n = 1;
    while (page + n < a->pages && a->frame[page] != 0 && a->frame[page + n] == a->frame[page] + n) {
        n++;
    }
    return n;
}

/* ── frames ─────────────────────────────────────────────────────────────── */

/* What devices see must be in memory, not in a cache: the zeroes before the
 * first uncached mapping, and whatever was cached before the frames go. */
static void settle(const struct area *a, phys_t phys, uint32_t pages) {
    if (a->cache == AREA_UNCACHED) {
        port.flush(phys, (uint64_t)pages * AREA_PAGE);
    }
}

/* Takes `pages` together and puts them in from `at` on. */
static int back(struct area *a, uint32_t at, uint32_t pages) {
    phys_t phys = 0;
    int rc = port.take(pages, &phys);
    if (rc != KERR_OK) {
        return rc;
    }
    settle(a, phys, pages);
    for (uint32_t i = 0; i < pages; i++) {
        a->frame[at + i] = (uint32_t)(phys / AREA_PAGE) + i;
    }
    a->backed += pages;
    stats.pages += pages;
    return KERR_OK;
}

static void unback(struct area *a) {
    for (uint32_t at = 0; at < a->pages;) {
        uint32_t n = run_at(a, at);
        if (a->frame[at] != 0) {
            settle(a, phys_of(a, at), n);
            port.give(phys_of(a, at), n);
        }
        at += n;
    }
    stats.pages -= a->backed;
    a->backed = 0;
}

/* All the frames a locked area starts with. On failure some may be in; the
 * caller gives them back. */
static int back_all(struct area *a) {
    int rc = KERR_OK;
    switch (a->lock) {
    case AREA_CONTIGUOUS:
        return back(a, 0, a->pages);
    case AREA_FULL_LOCK:
        for (uint32_t at = 0; rc == KERR_OK && at < a->pages; at++) {
            rc = back(a, at, 1);
            if (at % BREATHE_PAGES == BREATHE_PAGES - 1u) {
                port.breathe();
            }
        }
        return rc;
    default:
        return KERR_OK;
    }
}

/* ── life ───────────────────────────────────────────────────────────────── */

static bool makes_sense(const struct area_request *w) {
    bool modes = w->lock <= AREA_CONTIGUOUS && w->cache <= AREA_UNCACHED &&
                 !(w->lock == AREA_NO_LOCK && w->cache == AREA_UNCACHED);
    return modes && w->name != NULL && w->name[0] != '\0' && w->bytes != 0 &&
           w->bytes <= AREA_MAX_BYTES;
}

static void link_in(struct area *a) {
    a->next = all;
    a->link = &all;
    if (all != NULL) {
        all->link = &a->next;
    }
    all = a;
    stats.live++;
    stats.made++;
}

/* In one step: a program may have ten thousand buffers, and goes all at once. */
static void unlink_it(struct area *a) {
    if (a->link == NULL) {
        return; /* it never got that far */
    }
    *a->link = a->next;
    if (a->next != NULL) {
        a->next->link = a->link;
    }
    a->link = NULL;
    stats.live--;
}

/* The record of one, with no frames yet; NULL without memory. */
static struct area *new_record(const struct area_request *want) {
    uint32_t pages = (uint32_t)((want->bytes + AREA_PAGE - 1u) / AREA_PAGE);
    struct area *a = port.alloc((uint32_t)(sizeof *a + pages * sizeof a->frame[0]));
    if (a != NULL) {
        a->lock = want->lock;
        a->cache = want->cache;
        a->pages = pages;
        a->refs = 1;
    }
    return a;
}

static int make(const struct area_request *want, struct area **out) {
    struct area *a = makes_sense(want) ? new_record(want) : NULL;
    int rc = a != NULL ? back_all(a) : makes_sense(want) ? KERR_NOMEM : KERR_INVAL;
    if (rc == KERR_OK && kobject_register(&a->object, KOBJ_AREA, want->owner, want->name) == 0) {
        rc = KERR_NOSPC;
    }
    if (rc == KERR_OK) {
        link_in(a);
        *out = a;
    } else if (a != NULL) {
        unback(a);
        port.release(a);
    }
    return rc;
}

int area_create(const struct area_request *want, struct area **out) {
    int rc;
    *out = NULL;
    rc = make(want, out);
    stats.refused += rc != KERR_OK ? 1u : 0u;
    return rc;
}

static bool is_a_part(const struct area *of, uint64_t offset, uint64_t bytes) {
    uint64_t all_bytes = (uint64_t)of->pages * AREA_PAGE;
    return of->lock != AREA_NO_LOCK && bytes != 0 && offset % AREA_PAGE == 0 && bytes % AREA_PAGE == 0 &&
           offset < all_bytes && bytes <= all_bytes - offset;
}

int area_part(struct area *of, uint64_t offset, uint64_t bytes, const char *name, uint32_t owner, struct area **out) {
    const struct area_request want = {.name = name, .bytes = bytes, .lock = of->lock, .cache = of->cache, .owner = owner};
    struct area *a = is_a_part(of, offset, bytes) && name != NULL && name[0] != '\0' ? new_record(&want) : NULL;
    *out = NULL;
    if (a == NULL) {
        stats.refused++;
        return is_a_part(of, offset, bytes) ? KERR_NOMEM : KERR_INVAL;
    }
    for (uint32_t i = 0; i < a->pages; i++) {
        a->frame[i] = of->frame[offset / AREA_PAGE + i];
    }
    if (kobject_register(&a->object, KOBJ_AREA, owner, name) == 0) {
        port.release(a);
        stats.refused++;
        return KERR_NOSPC;
    }
    a->of = of;
    area_get(of);
    link_in(a);
    *out = a;
    return KERR_OK;
}

void area_get(struct area *a) {
    a->refs++;
}

void area_put(struct area *a) {
    if (--a->refs != 0) {
        return;
    }
    stats.waiting -= a->deleted ? 1u : 0u;
    if (a->kernel_map != NULL) {
        port.unmap(a);
    }
    unlink_it(a);
    kobject_unregister(&a->object);
    if (a->of != NULL) {
        area_put(a->of); /* the frames are its to give back */
    } else {
        unback(a);
    }
    port.release(a);
}

int area_delete(struct area *a) {
    if (a->deleted) {
        stats.deleted_twice++;
        return KERR_INVAL;
    }
    a->deleted = true;
    stats.waiting++;
    area_put(a);
    return KERR_OK;
}

/* Up to `most` of the owner's areas deleted in one walk of the list; how
 * many. Fewer than `most`: the walk reached the end, and there are no more. */
static uint32_t drop_some_of(uint32_t owner, uint32_t most) {
    uint32_t dropped = 0;
    struct area *a = all;
    while (a != NULL && dropped < most) {
        struct area *next = a->next; /* a may be gone after its delete */
        if (a->object.owner == owner && !a->deleted) {
            (void)area_delete(a);
            dropped++;
        }
        a = next;
    }
    return dropped;
}

/* **Others are let in after every few areas, and the list is then walked
 * from its head again**: a browser's process ends with thousands of
 * buffers, and giving them all back in one hold of the kernel lock was
 * 31 ms with every other hart, the pointer and the sound behind it
 * (2026-12-29, plan K4.2). From the head, because while others are in the
 * list may change under a pointer kept into it. */
uint32_t area_drop_owner(uint32_t owner) {
    uint32_t dropped = 0, now;
    do {
        now = drop_some_of(owner, DROPS_BETWEEN_BREATHS);
        dropped += now;
        if (now == DROPS_BETWEEN_BREATHS) {
            port.breathe();
        }
    } while (now == DROPS_BETWEEN_BREATHS);
    return dropped;
}

/* ── handing over ───────────────────────────────────────────────────────── */

/* Both directions are one flush: this hardware cannot drop a line without
 * writing it back, which is why the CPU must not touch what a device owns. */
static void sync(struct area *a, uint64_t offset, uint64_t bytes) {
    uint64_t end = (uint64_t)a->pages * AREA_PAGE;
    phys_t phys = 0;
    uint64_t run = 0;
    if (a->cache == AREA_UNCACHED || offset >= end) {
        return;
    }
    end = bytes < end - offset ? offset + bytes : end;
    while (offset < end && area_phys(a, offset, &phys, &run) == KERR_OK) {
        uint64_t n = end - offset < run ? end - offset : run;
        n = n < BREATHE_PAGES * AREA_PAGE ? n : BREATHE_PAGES * AREA_PAGE;
        port.flush(phys, n);
        offset += n;
        if (offset < end) {
            port.breathe();
        }
    }
}

void area_sync_for_device(struct area *a, uint64_t offset, uint64_t bytes) {
    sync(a, offset, bytes);
}

void area_sync_for_cpu(struct area *a, uint64_t offset, uint64_t bytes) {
    sync(a, offset, bytes);
}

/* ── questions ──────────────────────────────────────────────────────────── */

int area_phys(const struct area *a, uint64_t offset, phys_t *phys, uint64_t *run) {
    uint32_t page = (uint32_t)(offset / AREA_PAGE), in = (uint32_t)(offset % AREA_PAGE);
    if (a->lock == AREA_NO_LOCK || offset >= (uint64_t)a->pages * AREA_PAGE) {
        return KERR_INVAL;
    }
    *phys = phys_of(a, page) + in;
    if (run != NULL) { /* counted a page at a time: not asked for nothing (see area.h) */
        *run = (uint64_t)run_at(a, page) * AREA_PAGE - in;
    }
    return KERR_OK;
}

int area_page(struct area *a, uint64_t offset, phys_t *phys) {
    uint32_t page = (uint32_t)(offset / AREA_PAGE);
    int rc = KERR_OK;
    if (offset >= (uint64_t)a->pages * AREA_PAGE) {
        return KERR_INVAL;
    }
    if (a->frame[page] == 0) {
        rc = back(a, page, 1);
    }
    *phys = phys_of(a, page);
    return rc;
}

void area_each(bool (*fn)(const struct area *a, void *ctx), void *ctx) {
    for (const struct area *a = all; a != NULL && fn(a, ctx); a = a->next) {
    }
}

struct area *area_find(uint32_t id) {
    struct area *a = all;
    while (a != NULL && a->object.id != id) {
        a = a->next;
    }
    return a;
}

struct area_stats area_stats(void) {
    return stats;
}
