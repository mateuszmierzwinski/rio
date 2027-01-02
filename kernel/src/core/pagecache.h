/* pagecache — files' contents in memory, read and written there (plans K5.3
 * and K6.1).
 *
 * A `read` of a file looked its path up and went to the filesystem, whose
 * block cache holds 64 blocks; a `write` did the same and then forced the
 * whole filesystem to the device before it returned. Both now meet a file's
 * pages here: a read copies from them, a write copies into them and marks
 * them dirty, and returns.
 *
 * **When the filesystem has it.** A file's dirty pages are written to the
 * filesystem (`pagecache_flush`) when somebody asks (`fsync`, `sync`,
 * shutdown, a reader that goes past the cache) and by the kernel's flusher
 * every few seconds; whoever flushes has the filesystem write its log and
 * blocks to the device straight after. A power cut loses at most the writes of those seconds, never a
 * file's consistency: the filesystem's log decides what the disk means.
 *
 * **What a file here is.** One per volume and inode, never a path: `size` is
 * the file's length as programs see it, `disk_size` the length the
 * filesystem has, `disk_valid` how much of that is still the file's (a
 * truncate cuts it at once here and on the disk only at the next flush; what
 * lies past it on the disk is never read again). A page is absent, clean or
 * dirty; an absent one is read from the filesystem when first wanted, or is
 * zeroes past `disk_valid`.
 *
 * **Changed behind the cache** (`pagecache_invalidate`): what the kernel
 * writes or truncates by path. The file's dirty pages are written first, all
 * its pages dropped, and its length asked of the filesystem again at the
 * next use.
 *
 * Pure: memory, the filesystem and waiting are ports (`struct
 * pagecache_ports`), and `pagecache_test` runs it against a file kept in an
 * array. Callers hold one lock around every call (the kernel lock); a port
 * may sleep, and `busy` keeps a second caller out of a file meanwhile. */
#ifndef MINIKERN_CORE_PAGECACHE_H
#define MINIKERN_CORE_PAGECACHE_H

#include <stdbool.h>
#include <stdint.h>

#define PAGECACHE_PAGE 4096u
#define PAGECACHE_FILES 1024u
#define PAGECACHE_CHUNK 512u        /* pages a second-level table holds: 2 MiB of a file */
#define PAGECACHE_MAX_CHUNKS 32768u /* 64 GiB of one file */
#define PAGECACHE_RUN 64u           /* pages handed to the filesystem in one call */

struct pagecache_ports {
    void *self;
    /* A page of zeroes, named by a token of the port's (a frame). */
    int (*page_new)(void *self, uint64_t *token);
    void (*page_free)(void *self, uint64_t token);
    uint8_t *(*page_bytes)(void *self, uint64_t token);
    /* Somebody else uses the page too (a program maps it): not to be evicted. */
    bool (*page_shared)(void *self, uint64_t token);
    /* Tables: zeroed memory of `bytes`, NULL when there is none. */
    void *(*table_new)(void *self, uint32_t bytes);
    void (*table_free)(void *self, void *table);
    /* The filesystem. A read is short only at the file's end; a write may
     * grow the file; none of them reaches the device by itself. */
    int (*read)(void *self, uint64_t volume, uint64_t ino, uint64_t off, uint8_t *buf, uint32_t len,
                uint32_t *got);
    int (*write)(void *self, uint64_t volume, uint64_t ino, uint64_t off, const uint8_t *buf, uint32_t len);
    int (*truncate)(void *self, uint64_t volume, uint64_t ino, uint64_t size);
    int (*size)(void *self, uint64_t volume, uint64_t ino, uint64_t *size);
    /* Another caller is inside the file: let it go on, come back later. */
    void (*wait)(void *self);
    /* The caller may (+1) or may again (-1) be ended while asleep in a port. */
    void (*hold)(void *self, int delta);
};

struct pagecache_file {
    uint64_t volume, ino; /* ino 0: a free record */
    uint64_t size, disk_size, disk_valid;
    uint64_t **chunk; /* chunk[i][j]: page i * CHUNK + j, a token and flags, 0 when absent */
    uint32_t nchunks;
    uint32_t pages, dirty;
    uint64_t dirty_from; /* no dirty page lies below this one: where a flush starts */
    uint32_t refs;  /* descriptors and mappings that hold it */
    uint32_t users; /* inside a call that may sleep, or waiting to be */
    bool busy;
    bool stale;        /* changed behind the cache: the length is asked again */
    uint32_t storers;  /* mappings that may store: nobody is told when they do, so a flush that
                        * is asked to (`stored`) writes every page */
    uint64_t used; /* a clock's reading at the last use: the least recent idle file goes first */
    uint16_t chain; /* the next record of its bucket (`pagecache.bucket`), as index + 1; 0: the last */
};

struct pagecache {
    struct pagecache_ports ports;
    struct pagecache_file file[PAGECACHE_FILES];
    uint32_t top; /* one past the highest record ever used */
    /* **Records found by volume and inode through buckets** (2027-01-01): every `stat` asks whether a file
     * has a length here (`pagecache_find`), and that was a walk of up to 1,024 records, 80 KiB, each time. */
    uint16_t bucket[PAGECACHE_FILES]; /* the first record of each, as index + 1; 0: none */
    uint32_t free_hint;               /* a record freed lately: where a new file looks first */
    uint64_t clock;
    uint64_t pages, dirty; /* over every file */
    uint64_t hits, loads, written, evicted;
};

void pagecache_init(struct pagecache *c, const struct pagecache_ports *ports);

/* The file of (volume, ino), held once more: the one there is, or a new one
 * of `disk_size` bytes. KERR_NOMEM when every record is held or dirty. */
int pagecache_hold(struct pagecache *c, uint64_t volume, uint64_t ino, uint64_t disk_size,
                   struct pagecache_file **out);

/* Lets go. The pages stay, dirty ones too, for whoever flushes next and for
 * the next reader, until memory is wanted. */
int pagecache_release(struct pagecache *c, struct pagecache_file *f);

/* The record of (volume, ino) if there is one, held or idle; NULL if not. */
struct pagecache_file *pagecache_find(struct pagecache *c, uint64_t volume, uint64_t ino);

/* The file's length as programs see it. */
int pagecache_size(struct pagecache *c, struct pagecache_file *f, uint64_t *size);

/* Up to n bytes at off into buf: how many, 0 at or past the end, or an error. */
int32_t pagecache_read(struct pagecache *c, struct pagecache_file *f, uint64_t off, uint8_t *buf, uint32_t n);

/* Who takes a read's bytes straight from the pages, with no buffer between (`pagecache_read_to`). `ready` is
 * asked before each piece and may do anything, giving memory up included (the kernel's makes the program's
 * pages writable); `take` is then handed the page's own bytes, with nothing in between that could take the
 * page away, and must neither wait nor ask for memory. */
struct pagecache_taker {
    int (*ready)(void *self, uint32_t done, uint32_t n);
    void (*take)(void *self, uint32_t done, const uint8_t *bytes, uint32_t n);
    void *self;
};

/* `pagecache_read` into a taker: the same bytes and the same answer, copied once. */
int32_t pagecache_read_to(struct pagecache *c, struct pagecache_file *f, uint64_t off, uint32_t n,
                          const struct pagecache_taker *to);

/* n bytes at off from buf, growing the file when they reach past its end:
 * n, or an error. */
int32_t pagecache_write(struct pagecache *c, struct pagecache_file *f, uint64_t off, const uint8_t *buf,
                        uint32_t n);

int pagecache_truncate(struct pagecache *c, struct pagecache_file *f, uint64_t size);

/* The token of the page at index `page`, read or made if absent, and never
 * evicted from now on: for a mapping, which shares it. A mapper that may
 * store raises `storers` itself. */
int pagecache_page(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint64_t *token);

/* The same without reading anything: false when the page is absent. Does
 * not sleep. */
bool pagecache_peek(const struct pagecache_file *f, uint64_t page, uint64_t *token);

/* The file's dirty pages to the filesystem, and its length. With `stored`,
 * every page of a file that has storing mappers. */
int pagecache_flush(struct pagecache *c, struct pagecache_file *f, bool stored);

/* Whether the filesystem lacks something of any file: a dirty page, or a
 * length. Does not sleep. */
bool pagecache_any_behind(const struct pagecache *c);

/* Every file's. The first error is returned; the rest are still tried. */
int pagecache_flush_all(struct pagecache *c, bool stored);

/* (volume, ino) is about to change behind the cache: see the top. */
void pagecache_invalidate(struct pagecache *c, uint64_t volume, uint64_t ino);

/* (volume, ino) is no more (removed with nobody holding it): its pages,
 * dirty ones too, are dropped and nothing is written. */
void pagecache_discard(struct pagecache *c, uint64_t volume, uint64_t ino);

/* Every idle file of a volume (0: of any) is forgotten, its dirty pages
 * written first (an unmount). */
void pagecache_forget_volume(struct pagecache *c, uint64_t volume);

/* Frees up to `want` clean pages nobody shares, of the least recently used
 * files first: how many. Does not sleep. */
uint32_t pagecache_shrink(struct pagecache *c, uint32_t want);

#endif
