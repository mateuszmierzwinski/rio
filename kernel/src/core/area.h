/* area — a named, counted region of memory (plan K2, docs/kernel/areas.md).
 *
 * The bookkeeping: which frames, who holds it, when it goes. Frames, memory
 * for the records and the cache flush are ports, so this is pure and
 * host-tested. Callers hold the kernel lock.
 *
 * **An area lives as long as anybody holds it.** Its creator's hold is given
 * back once, by `area_delete`; a mapping or a job of a device takes its own
 * with `area_get`. The last `area_put` gives the frames back. */
#ifndef MINIKERN_CORE_AREA_H
#define MINIKERN_CORE_AREA_H

#include <stdbool.h>
#include <stdint.h>

#include "core/kobject.h"
#include "core/types.h"

#define AREA_PAGE 4096u
#define AREA_MAX_BYTES (1ull << 30)

enum area_lock {
    AREA_NO_LOCK,    /* frames come at the first touch; no device may see it */
    AREA_FULL_LOCK,  /* all there from the start, anywhere */
    AREA_CONTIGUOUS, /* all there, in one run */
};

enum area_cache {
    AREA_CACHED,
    /* Every mapping goes past the caches. **Only for a device that does not look
     * in them** (GPU, display): one that does never meets what the CPU writes. */
    AREA_UNCACHED,
};

struct area_request {
    const char *name; /* required */
    uint64_t bytes;   /* rounded up to pages */
    enum area_lock lock;
    enum area_cache cache;
    uint32_t owner; /* the pid, 0 for the kernel */
};

struct area {
    struct kobject object; /* its id, name and owner */
    enum area_lock lock;
    enum area_cache cache;
    uint32_t refs;
    uint32_t pages;
    uint32_t backed;  /* pages that have a frame: all, but for NO_LOCK */
    uint32_t mapped;  /* user mappings of it */
    bool deleted;     /* its creator is done with it */
    struct area *of;  /* a part (`area_part`): the area whose frames these are, held; NULL: its own */
    void *kernel_map; /* where the kernel sees it, NULL until asked (K2.5) */
    struct area *next, **link; /* link: what points to this one */
    uint32_t frame[]; /* page numbers; 0: none yet */
};

struct area_ports {
    void *(*alloc)(uint32_t bytes); /* zeroed, or NULL */
    void (*release)(void *p);
    /* `pages` frames in a row, full of zeroes; KERR_NOMEM without. */
    int (*take)(uint32_t pages, phys_t *phys);
    void (*give)(phys_t phys, uint32_t pages);
    /* Writes a range back and drops it from every cache. */
    void (*flush)(phys_t phys, uint64_t bytes);
    /* Undoes what gave `kernel_map`. */
    void (*unmap)(struct area *a);
    /* Lets others have the kernel lock for a moment, in long work. */
    void (*breathe)(void);
};

struct area_stats {
    uint32_t live;
    uint32_t waiting; /* deleted, and still held */
    uint64_t pages;   /* frames in all of them */
    uint64_t made;
    uint64_t refused;
    uint64_t deleted_twice;
};

void area_init(const struct area_ports *ports);

/* **May let the kernel lock go for moments**, as zeroing much memory takes
 * long; so may the syncs. KERR_INVAL for a request that makes no sense, or that the modes cannot
 * give; KERR_NOMEM without frames; KERR_NOSPC when the object registry is
 * full, as an area that cannot be listed could leak unseen. */
int area_create(const struct area_request *want, struct area **out);

/* **A part of an area**: an area of its own over `bytes` of `of` from
 * `offset` (whole pages both), the same frames and the same kind of memory.
 * What takes a whole area, at offset 0, can be given a part so: the GPU a
 * window's picture inside a shared surface. The part holds `of`; its frames
 * are given back by `of` alone. KERR_INVAL for a range that is not whole
 * pages inside `of`, or an `of` whose frames come at the first touch. */
int area_part(struct area *of, uint64_t offset, uint64_t bytes, const char *name, uint32_t owner, struct area **out);

/* Gives back the creator's hold. A second time is refused and counted. */
int area_delete(struct area *a);

void area_get(struct area *a);
void area_put(struct area *a);

/* Where offset is in memory, and how many bytes from there lie together:
 * walked from 0, that is the area's scatter list. KERR_INVAL past the end and
 * for NO_LOCK, whose frames come and may one day go. **`run` may be NULL, and
 * is for whoever does not need it**: the run is counted a page at a time, to
 * the area's end when its frames lie together. */
int area_phys(const struct area *a, uint64_t offset, phys_t *phys, uint64_t *run);

/* The frame of the page at offset, for a mapping: made now if NO_LOCK has
 * none there yet. */
int area_page(struct area *a, uint64_t offset, phys_t *phys);

/* The two hand-overs of a cached range (areas.md 2.4): to a device before it
 * looks, and to the CPU after the device is done. Between the two the range is
 * the device's, and the CPU keeps off it. Nothing to do for an uncached area;
 * a range past the end is cut. */
void area_sync_for_device(struct area *a, uint64_t offset, uint64_t bytes);
void area_sync_for_cpu(struct area *a, uint64_t offset, uint64_t bytes);

/* Deletes what a process that ends still owns; returns how many. What others
 * hold of it, a device at work, stays until they let go. */
uint32_t area_drop_owner(uint32_t owner);

/* Every area, newest first, until fn says stop. */
void area_each(bool (*fn)(const struct area *a, void *ctx), void *ctx);
struct area *area_find(uint32_t id);

struct area_stats area_stats(void);

#endif
