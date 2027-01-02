/* filecache — which files' contents are held in memory, and who uses them.
 *
 * A file a program maps or runs is read whole (the fault path cannot wait
 * for a disk). Each open used to read it for itself: five processes of one
 * program read its 140 MB library five times and kept five copies. Here a
 * file's contents are read once, shared by everybody who asks while they
 * are sound, and **kept after the last of them is done**, for as long as no
 * program wants the memory: memory nobody uses is the filesystem's cache.
 *
 * This is the bookkeeping only, with no memory and no disk of its own: the
 * kernel's half (`kernel/filecache.h`) reads, frees and waits. An entry is
 * known by its volume and inode, never by a path: two names of one file are
 * one entry, and a name given to another file is another.
 *
 *   LOADING  somebody is reading it; who else wants it waits for them
 *   READY    its bytes are there; a lookup finds it
 *   STALE    the file changed (or was forgotten while loading): no lookup
 *            finds it, and its bytes go when its last holder is done
 *
 * All of it is used under the kernel lock.
 */
#ifndef MINIKERN_CORE_FILECACHE_H
#define MINIKERN_CORE_FILECACHE_H

#include <stdbool.h>
#include <stdint.h>

#define FILECACHE_ENTRIES 512u

enum filecache_state { FILECACHE_FREE = 0, FILECACHE_LOADING, FILECACHE_READY, FILECACHE_STALE };

struct filecache_entry {
    uint64_t volume;
    uint64_t ino;
    const uint8_t *bytes;
    uint32_t size;
    uint32_t holds;
    uint64_t stamp; /* when it was last taken or given back: the oldest idle one goes first */
    uint8_t state;
};

struct filecache {
    struct filecache_entry entries[FILECACHE_ENTRIES];
    uint32_t top; /* one past the highest entry ever used: a search goes no further */
    uint64_t clock;
    uint64_t bytes;      /* in READY and STALE entries */
    uint64_t idle_bytes; /* in READY entries nobody holds: what a shrink can give back */
    uint64_t hits, misses, evictions, forgotten;
};

/* The entry for a file, LOADING or READY, or NULL. */
struct filecache_entry *filecache_find(struct filecache *c, uint64_t volume, uint64_t ino);

/* A new entry for a file somebody is about to read, LOADING and held once
 * by them. NULL when every entry is in use: evict and ask again, or read
 * without the cache. */
struct filecache_entry *filecache_begin(struct filecache *c, uint64_t volume, uint64_t ino);

/* The read ended well: the entry has its bytes. It is READY unless the file
 * was forgotten meanwhile, when it stays STALE for its reader alone. */
void filecache_ready(struct filecache *c, struct filecache_entry *e, const uint8_t *bytes, uint32_t size);

/* The read failed: the entry is free again. */
void filecache_fail(struct filecache *c, struct filecache_entry *e);

/* One more user of a READY entry. */
void filecache_hold(struct filecache *c, struct filecache_entry *e);

/* The entry whose bytes these are, or NULL for bytes that are not the cache's. */
struct filecache_entry *filecache_of(struct filecache *c, const uint8_t *bytes);

/* One user less. Returns the bytes to free (and their size) when that was
 * the last user of a STALE entry, else NULL: a READY entry stays, idle, for
 * the next who asks. */
const uint8_t *filecache_release(struct filecache *c, struct filecache_entry *e, uint32_t *size);

/* The file changed: no lookup finds its entry again. Returns the bytes to
 * free (and their size) when nobody holds them, else NULL (they go with the
 * last holder). */
const uint8_t *filecache_forget(struct filecache *c, uint64_t volume, uint64_t ino, uint32_t *size);

/* Lets the idle entry go that was used longest ago. Returns its bytes to
 * free and their size, or NULL when no entry is idle. */
const uint8_t *filecache_evict(struct filecache *c, uint32_t *size);

#endif
