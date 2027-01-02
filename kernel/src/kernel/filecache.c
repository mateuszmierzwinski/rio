#include "kernel/filecache.h"
#include "kernel/filepages.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/filecache.h"
#include "kernel/areas.h"
#include "kernel/fdobjects.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"

#define PAGE_BYTES 4096u

/* How long a thread waits for another's read before it looks again. A net:
 * the reader wakes who waits. */
#define WAIT_SLICE_NS 20000000ull

/* What the cache leaves free whatever it is offered: the kernel's own
 * allocations cannot ask it to shrink (the heap would be freeing inside its
 * own allocation), so they must find frames without it. Twice the reserve
 * user pages leave, 128 MiB on the board. */
#define KEEP_FREE_PAGES 32768u

static struct filecache cache;
static bool off;
static uint64_t waits, unshared, refused_changes;

void filecache_enable(bool on) {
    off = !on;
}

void filecache_sizes(uint64_t *held, uint64_t *idle) {
    *held = cache.bytes;
    *idle = cache.idle_bytes;
}

/* **A file no run of frames was found for** (2026-12-26). The cache keeps a
 * file as one run, because everybody reads it as bytes that follow each
 * other; after hours of use the free memory is in pieces, and a 239 MiB
 * library found no run with 6.5 GiB free and the caches empty. Such a file's
 * frames are an area's, wherever they are, and the kernel reads them through
 * its window for areas, where they follow each other again. Only the frame
 * behind a byte differs (`filecache_frame`). */
#define SPREAD_FILES 8u

static struct spread_file {
    const uint8_t *bytes; /* in the window; NULL: free */
    struct area *area;
    uint32_t pages;
} spread[SPREAD_FILES];

static uint64_t files_spread;

/* Counts up once before the table above is changed and once after: odd while it changes. A reader that holds
 * no kernel lock (`filecache_frame_steady`) reads it before and after and takes no answer that a change
 * could have touched. */
static uint64_t spread_changes;

static void the_table_changes(void) {
    (void)__atomic_add_fetch(&spread_changes, 1u, __ATOMIC_ACQ_REL);
}

/* The spread file `at` lies in, or NULL: then it is in a run of its own. */
static struct spread_file *spread_of(const uint8_t *at) {
    for (uint32_t i = 0; i < SPREAD_FILES; i++) {
        if (spread[i].bytes != NULL && at >= spread[i].bytes &&
            at < spread[i].bytes + (uint64_t)spread[i].pages * PAGE_BYTES) {
            return &spread[i];
        }
    }
    return NULL;
}

phys_t filecache_frame(const uint8_t *at) {
    const struct spread_file *s = spread_of(at);
    phys_t frame = 0;
    if (s == NULL) {
        return mmu_virt_to_phys(at);
    }
    /* **The frame alone, not the run it begins** (2027-01-01): the run was counted a page at a time to the
     * end of the file's frames, 60,000 steps and 43 us for a page of a 235 MiB library, at every page fault
     * of a program that maps it. */
    return area_phys(s->area, (uint64_t)(at - s->bytes), &frame, NULL) == KERR_OK ? frame : 0;
}

bool filecache_frame_steady(const uint8_t *at, phys_t *frame) {
    uint64_t before = __atomic_load_n(&spread_changes, __ATOMIC_ACQUIRE);
    phys_t found;
    if ((before & 1u) != 0u) {
        return false;
    }
    found = filecache_frame(at);
    if (__atomic_load_n(&spread_changes, __ATOMIC_ACQUIRE) != before || found == 0) {
        return false;
    }
    *frame = found;
    return true;
}

/* How many page frames hold `size` bytes of a file: at least one. */
static uint32_t pages_of(uint32_t size) {
    return size == 0 ? 1u : (uint32_t)(((uint64_t)size + PAGE_BYTES - 1u) / PAGE_BYTES);
}

/* Gives a file's frames back: each goes when its last user does, and a
 * program that still maps one keeps it (`mem_free_pages` counts holders). */
static void free_contents(const uint8_t *bytes, uint32_t size) {
    struct spread_file *s = bytes != NULL ? spread_of(bytes) : NULL;
    if (s != NULL) {
        the_table_changes();
        (void)area_delete(s->area); /* each frame goes when its last program lets it go */
        *s = (struct spread_file){0};
        the_table_changes();
    } else if (bytes != NULL) {
        (void)mem_free_pages(mmu_virt_to_phys(bytes), pages_of(size));
    }
}

uint32_t filecache_shrink(uint32_t pages) {
    uint32_t freed = 0, size = 0;
    while (freed < pages) {
        const uint8_t *bytes = filecache_evict(&cache, &size);
        if (bytes == NULL) {
            break;
        }
        free_contents(bytes, size);
        freed += pages_of(size);
    }
    return freed;
}

/* Gives idle contents back while less is free than the kernel needs. */
static void keep_memory_free(void) {
    uint32_t free_now = mem_free_pages_count();
    if (free_now < KEEP_FREE_PAGES) {
        (void)filecache_shrink(KEEP_FREE_PAGES - free_now);
    }
}

/* Reads the file for nobody but the caller, as before there was a cache. */
static int read_unshared(const char *path, uint32_t limit, const uint8_t **bytes, uint32_t *size) {
    uint8_t *own = NULL;
    int rc = xfsmount_read_file(path, limit, &own, size);
    if (rc == KERR_NOMEM && filecache_shrink(UINT32_MAX) != 0) {
        rc = xfsmount_read_file(path, limit, &own, size);
    }
    *bytes = own;
    unshared++;
    return rc;
}

/* A ready entry for the file, held for the caller: after waiting for
 * whoever reads it now. NULL when the cache has none (or an outdated one,
 * dropped here: its size is not the file's). */
static struct filecache_entry *take_ready(uint64_t volume, uint64_t ino, uint64_t size_now) {
    for (;;) {
        struct filecache_entry *e = filecache_find(&cache, volume, ino);
        if (e == NULL) {
            return NULL;
        }
        if (e->state == FILECACHE_LOADING) {
            waits++;
            (void)sched_wait_on(e, timer_ns() + WAIT_SLICE_NS);
            continue;
        }
        if (e->size != size_now) {
            uint32_t size = 0;
            refused_changes++;
            free_contents(filecache_forget(&cache, volume, ino, &size), size);
            return NULL;
        }
        filecache_hold(&cache, e);
        return e;
    }
}

/* A new entry, an idle one let go for it when the table is full. */
static struct filecache_entry *begin_entry(uint64_t volume, uint64_t ino) {
    struct filecache_entry *e = filecache_begin(&cache, volume, ino);
    uint32_t size = 0;
    if (e == NULL) {
        free_contents(filecache_evict(&cache, &size), size);
        e = filecache_begin(&cache, volume, ino);
    }
    return e;
}

/* Frames for a file of `size` bytes, with the file read into them and the
 * rest of the last one zero: **whole page frames, because programs map
 * them** (`uspace.c` puts these very frames into a private mapping, and
 * copies one only when it is written). The harts are told the frames hold
 * new code, since a mapping may run them. */
/* Frames for `pages` pages anywhere, as an area the kernel sees whole: for a
 * file no run was found for. NULL when there is no place left to note one,
 * no memory, or no room in the window. */
static uint8_t *spread_frames(uint32_t pages) {
    const struct area_request want = {.name = "a mapped file", .bytes = (uint64_t)pages * PAGE_BYTES,
                                      .lock = AREA_FULL_LOCK, .cache = AREA_CACHED};
    struct spread_file *slot = NULL;
    void *seen = NULL;
    for (uint32_t i = 0; i < SPREAD_FILES && slot == NULL; i++) {
        slot = spread[i].bytes == NULL ? &spread[i] : NULL;
    }
    if (slot == NULL) {
        return NULL;
    }
    the_table_changes();
    if (area_create(&want, &slot->area) != KERR_OK) {
        the_table_changes();
        return NULL;
    }
    if (area_map_kernel(slot->area, &seen) != KERR_OK) {
        (void)area_delete(slot->area);
        the_table_changes();
        return NULL;
    }
    slot->pages = pages;
    slot->bytes = seen;
    the_table_changes();
    files_spread++;
    return seen;
}

static int read_into_frames(const char *path, uint32_t size, uint8_t **out) {
    phys_t run = 0;
    uint8_t *bytes;
    int rc = mem_alloc_user_run(pages_of(size), &run);
    bytes = rc == KERR_OK ? mmu_phys_to_virt(run) : (rc == KERR_NOMEM ? spread_frames(pages_of(size)) : NULL);
    if (bytes == NULL) {
        return rc;
    }
    rc = xfsmount_read_file_into(path, bytes, size);
    if (rc != KERR_OK) {
        free_contents(bytes, size);
        return rc;
    }
    for (uint64_t i = size; i < (uint64_t)pages_of(size) * PAGE_BYTES; i++) {
        bytes[i] = 0;
    }
    mmu_sync_code_everywhere();
    *out = bytes;
    return KERR_OK;
}

/* Reads the file into its entry, which the caller then holds. **The thread
 * is held while it reads**: ended in its sleep, it would leave an entry
 * that says "being read" for ever, and everybody who wants the file waiting
 * for it. */
static int load_entry(struct filecache_entry *e, const char *path, uint32_t size) {
    uint8_t *bytes = NULL;
    int rc;
    sched_hold(1);
    rc = read_into_frames(path, size, &bytes);
    if (rc == KERR_OK) {
        filecache_ready(&cache, e, bytes, size);
    } else {
        filecache_fail(&cache, e);
    }
    sched_hold(-1);
    (void)sched_wake_on(e, SCHED_MAX_THREADS);
    return rc;
}

static int read_file(const char *path, uint32_t limit, const uint8_t **bytes, uint32_t *size);

/* **What programs wrote and the filesystem lacks goes there first**
 * (kernel/filepages.h): this cache reads the filesystem, and a program run or
 * mapped privately right after it was written must be the program as
 * written. */
int filecache_read_file(const char *path, uint32_t limit, const uint8_t **bytes, uint32_t *size) {
    filepages_flush_path(path);
    return read_file(path, limit, bytes, size);
}

static int read_file(const char *path, uint32_t limit, const uint8_t **bytes, uint32_t *size) {
    uint64_t volume = 0, ino = 0, size_now = 0;
    struct filecache_entry *e;
    int rc;
    *bytes = NULL;
    if (off || xfsmount_file_key(path, &volume, &ino, &size_now) != KERR_OK ||
        fdobjects_writers_of(path) != 0) {
        return read_unshared(path, limit, bytes, size);
    }
    if (size_now > limit) {
        return KERR_FBIG;
    }
    e = take_ready(volume, ino, size_now);
    if (e == NULL) {
        e = begin_entry(volume, ino);
        if (e == NULL) {
            return read_unshared(path, limit, bytes, size);
        }
        rc = load_entry(e, path, (uint32_t)size_now);
        if (rc != KERR_OK) {
            return read_unshared(path, limit, bytes, size); /* no run of frames, or it changed: as before the cache */
        }
        keep_memory_free();
    }
    *bytes = e->bytes;
    *size = e->size;
    return KERR_OK;
}

void filecache_done(const uint8_t *bytes) {
    struct filecache_entry *e = filecache_of(&cache, bytes);
    uint32_t size = 0;
    if (e == NULL) {
        kfree((void *)bytes); /* read for its caller alone */
        return;
    }
    free_contents(filecache_release(&cache, e, &size), size);
}

void filecache_forget_file(uint64_t volume, uint64_t ino) {
    uint32_t held = 0;
    free_contents(filecache_forget(&cache, volume, ino, &held), held);
}

void filecache_forget_path(const char *path) {
    uint64_t volume = 0, ino = 0, size = 0;
    if (xfsmount_file_key(path, &volume, &ino, &size) == KERR_OK) {
        uint32_t held = 0;
        free_contents(filecache_forget(&cache, volume, ino, &held), held);
    }
}

bool filecache_frames(const uint8_t *bytes) {
    return filecache_of(&cache, bytes) != NULL;
}

uint32_t filecache_report(char *out, uint32_t room) {
    uint32_t files = 0, held = 0;
    for (uint32_t i = 0; i < FILECACHE_ENTRIES; i++) {
        files += cache.entries[i].state != FILECACHE_FREE ? 1u : 0u;
        held += cache.entries[i].holds != 0 ? 1u : 0u;
    }
    return (uint32_t)kfmt_snprintf(
        out, room,
        "files: %u\nin_use: %u\nbytes: %llu\nidle_bytes: %llu\nhits: %llu\nmisses: %llu\n"
        "evictions: %llu\nforgotten: %llu\nwaited_for_a_read: %llu\nread_unshared: %llu\n"
        "outdated_by_size: %llu\npages_mapped_shared: %llu\npages_mapped_copied: %llu\n"
        "runs_made_room_for: %llu\nfiles_spread: %llu\nexec_pages_shared: %llu\n",
        files, held, (unsigned long long)cache.bytes, (unsigned long long)cache.idle_bytes,
        (unsigned long long)cache.hits, (unsigned long long)cache.misses,
        (unsigned long long)cache.evictions, (unsigned long long)cache.forgotten,
        (unsigned long long)waits, (unsigned long long)unshared, (unsigned long long)refused_changes,
        (unsigned long long)uspace_file_pages_shared(), (unsigned long long)uspace_file_pages(),
        (unsigned long long)mem_runs_made_room_for(), (unsigned long long)files_spread,
        (unsigned long long)uspace_exec_pages_shared());
}
