#include "kernel/filecache.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/filecache.h"
#include "kernel/fdobjects.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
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

uint32_t filecache_shrink(uint32_t pages) {
    uint32_t freed = 0, size = 0;
    while (freed < pages) {
        const uint8_t *bytes = filecache_evict(&cache, &size);
        if (bytes == NULL) {
            break;
        }
        kfree((void *)bytes);
        freed += (size + PAGE_BYTES - 1u) / PAGE_BYTES;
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
            refused_changes++;
            kfree((void *)filecache_forget(&cache, volume, ino));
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
        kfree((void *)filecache_evict(&cache, &size));
        e = filecache_begin(&cache, volume, ino);
    }
    return e;
}

/* Reads the file into its entry, which the caller then holds. **The thread
 * is held while it reads**: ended in its sleep, it would leave an entry
 * that says "being read" for ever, and everybody who wants the file waiting
 * for it. */
static int load_entry(struct filecache_entry *e, const char *path, uint32_t limit) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    int rc;
    sched_hold(1);
    rc = xfsmount_read_file(path, limit, &bytes, &size);
    if (rc == KERR_NOMEM && filecache_shrink(UINT32_MAX) != 0) {
        rc = xfsmount_read_file(path, limit, &bytes, &size);
    }
    if (rc == KERR_OK) {
        filecache_ready(&cache, e, bytes, size);
    } else {
        filecache_fail(&cache, e);
    }
    sched_hold(-1);
    (void)sched_wake_on(e, SCHED_MAX_THREADS);
    return rc;
}

int filecache_read_file(const char *path, uint32_t limit, const uint8_t **bytes, uint32_t *size) {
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
        rc = load_entry(e, path, limit);
        if (rc != KERR_OK) {
            return rc;
        }
        keep_memory_free();
    }
    *bytes = e->bytes;
    *size = e->size;
    return KERR_OK;
}

void filecache_done(const uint8_t *bytes) {
    struct filecache_entry *e = filecache_of(&cache, bytes);
    if (e == NULL) {
        kfree((void *)bytes); /* read for its caller alone */
        return;
    }
    kfree((void *)filecache_release(&cache, e));
}

void filecache_forget_path(const char *path) {
    uint64_t volume = 0, ino = 0, size = 0;
    if (xfsmount_file_key(path, &volume, &ino, &size) == KERR_OK) {
        kfree((void *)filecache_forget(&cache, volume, ino));
    }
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
        "outdated_by_size: %llu\n",
        files, held, (unsigned long long)cache.bytes, (unsigned long long)cache.idle_bytes,
        (unsigned long long)cache.hits, (unsigned long long)cache.misses,
        (unsigned long long)cache.evictions, (unsigned long long)cache.forgotten,
        (unsigned long long)waits, (unsigned long long)unshared, (unsigned long long)refused_changes);
}
