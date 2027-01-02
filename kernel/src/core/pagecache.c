/* pagecache — see pagecache.h. */
#include "core/bytes.h"
#include "core/pagecache.h"

#include <stddef.h>

#include "core/errno.h"

/* A page's entry is its token (page-aligned, so the low bits are free) and: */
#define DIRTY 1ull     /* holds what the filesystem does not */
#define WRITEBACK 2ull /* being written to the filesystem now: not to be freed */
#define PINNED 4ull    /* given to a mapping: never evicted */
#define FLAGS 7ull

void pagecache_init(struct pagecache *c, const struct pagecache_ports *ports) {
    uint8_t *bytes = (uint8_t *)c; /* in place: the record is far too large for a stack */
    for (uint64_t i = 0; i < sizeof *c; i++) {
        bytes[i] = 0;
    }
    c->ports = *ports;
}

static uint8_t *bytes_of(struct pagecache *c, uint64_t entry) {
    return c->ports.page_bytes(c->ports.self, entry & ~FLAGS);
}

/* The entry of a page, or NULL when its table was never made. */
static uint64_t *entry_of(const struct pagecache_file *f, uint64_t page) {
    uint64_t chunk = page / PAGECACHE_CHUNK;
    return chunk < f->nchunks && f->chunk[chunk] != NULL ? &f->chunk[chunk][page % PAGECACHE_CHUNK] : NULL;
}

/* Makes room in the first-level table for chunk `want`. */
static int grow_chunks(struct pagecache *c, struct pagecache_file *f, uint64_t want) {
    uint32_t n = f->nchunks == 0 ? 8u : f->nchunks;
    uint64_t **bigger;
    if (want >= PAGECACHE_MAX_CHUNKS) {
        return KERR_FBIG;
    }
    while (n <= want) {
        n *= 2u;
    }
    bigger = c->ports.table_new(c->ports.self, n * (uint32_t)sizeof *bigger);
    if (bigger == NULL) {
        return KERR_NOMEM;
    }
    for (uint32_t i = 0; i < f->nchunks; i++) {
        bigger[i] = f->chunk[i];
    }
    if (f->chunk != NULL) {
        c->ports.table_free(c->ports.self, f->chunk);
    }
    f->chunk = bigger;
    f->nchunks = n;
    return KERR_OK;
}

/* The entry of a page, its tables made when they were not there. */
static int entry_made(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint64_t **out) {
    uint64_t chunk = page / PAGECACHE_CHUNK;
    int rc = chunk < f->nchunks ? KERR_OK : grow_chunks(c, f, chunk);
    if (rc != KERR_OK) {
        return rc;
    }
    if (f->chunk[chunk] == NULL) {
        f->chunk[chunk] = c->ports.table_new(c->ports.self, PAGECACHE_CHUNK * (uint32_t)sizeof(uint64_t));
        if (f->chunk[chunk] == NULL) {
            return KERR_NOMEM;
        }
    }
    *out = &f->chunk[chunk][page % PAGECACHE_CHUNK];
    return KERR_OK;
}

/* One caller at a time does what may sleep in a file, and is not ended in
 * the middle of it. */
static void enter(struct pagecache *c, struct pagecache_file *f) {
    f->users++;
    while (f->busy) {
        c->ports.wait(c->ports.self);
    }
    f->busy = true;
    c->ports.hold(c->ports.self, 1);
}

static void leave(struct pagecache *c, struct pagecache_file *f) {
    f->busy = false;
    f->users--;
    c->ports.hold(c->ports.self, -1);
}

/* `page` is the entry's place in the file: no dirty page lies below
 * `f->dirty_from`, which is what lets a flush start there. */
static void mark_dirty(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint64_t *entry) {
    f->dirty_from = page < f->dirty_from ? page : f->dirty_from;
    if ((*entry & DIRTY) == 0) {
        *entry |= DIRTY;
        f->dirty++;
        c->dirty++;
    }
}

static void mark_clean(struct pagecache *c, struct pagecache_file *f, uint64_t *entry) {
    if ((*entry & DIRTY) != 0) {
        *entry &= ~DIRTY;
        f->dirty--;
        c->dirty--;
    }
}

/* Gives a page back and empties its entry. */
static void drop_page(struct pagecache *c, struct pagecache_file *f, uint64_t *entry) {
    mark_clean(c, f, entry);
    c->ports.page_free(c->ports.self, *entry & ~FLAGS);
    *entry = 0;
    f->pages--;
    c->pages--;
}

/* Drops every page from index `first` on. */
/* **Only as far as there are pages** (2027-01-02): a file of one page had all 512 entries of its table
 * looked at, twice when it was removed (once to drop the page, once more as its record was let go): 9,000
 * cycles to give one page back. */
static void drop_from(struct pagecache *c, struct pagecache_file *f, uint64_t first) {
    for (uint64_t chunk = first / PAGECACHE_CHUNK; f->pages != 0 && chunk < f->nchunks; chunk++) {
        uint64_t *table = f->chunk[chunk];
        for (uint32_t i = 0; table != NULL && f->pages != 0 && i < PAGECACHE_CHUNK; i++) {
            if (table[i] != 0 && chunk * PAGECACHE_CHUNK + i >= first) {
                drop_page(c, f, &table[i]);
            }
        }
    }
}

/* With the file entered: its length asked again after a change behind the
 * cache. */
static int refresh(struct pagecache *c, struct pagecache_file *f) {
    uint64_t size = 0;
    int rc;
    if (!f->stale) {
        return KERR_OK;
    }
    rc = c->ports.size(c->ports.self, f->volume, f->ino, &size);
    if (rc == KERR_OK) {
        f->size = f->disk_size = f->disk_valid = size;
        f->stale = false;
    }
    return rc;
}

static int refreshed(struct pagecache *c, struct pagecache_file *f) {
    int rc = KERR_OK;
    if (f->stale) {
        enter(c, f);
        rc = refresh(c, f);
        leave(c, f);
    }
    f->used = ++c->clock;
    return rc;
}

/* With the file entered: page `page` made present, from the filesystem
 * where it has it (`fill`), else zeroes. */
static int make_present(struct pagecache *c, struct pagecache_file *f, uint64_t page, bool fill,
                        uint64_t **out) {
    uint64_t off = page * PAGECACHE_PAGE, token = 0;
    uint32_t want = 0, got = 0;
    int rc = entry_made(c, f, page, out);
    if (rc != KERR_OK || **out != 0) {
        return rc; /* another caller made it while this one waited */
    }
    rc = c->ports.page_new(c->ports.self, &token);
    if (rc != KERR_OK) {
        return rc;
    }
    if (fill && off < f->disk_valid) {
        want = f->disk_valid - off < PAGECACHE_PAGE ? (uint32_t)(f->disk_valid - off) : PAGECACHE_PAGE;
        rc = c->ports.read(c->ports.self, f->volume, f->ino, off, c->ports.page_bytes(c->ports.self, token),
                           want, &got);
    }
    if (rc != KERR_OK) {
        c->ports.page_free(c->ports.self, token);
        return rc;
    }
    **out = token;
    f->pages++;
    c->pages++;
    c->loads += want != 0 ? 1u : 0u;
    return KERR_OK;
}

/* The entry of page `page`, present: as it is, or made (`fill` as above). */
static int present(struct pagecache *c, struct pagecache_file *f, uint64_t page, bool fill, uint64_t **out) {
    int rc;
    *out = entry_of(f, page);
    if (*out != NULL && **out != 0) {
        c->hits++;
        return KERR_OK;
    }
    enter(c, f);
    rc = make_present(c, f, page, fill, out);
    leave(c, f);
    return rc;
}

static void copy(uint8_t *to, const uint8_t *from, uint32_t n) {
    (void)memcpy(to, from, n); /* a page and a caller's buffer: never the same memory */
}

static uint32_t bucket_of(uint64_t volume, uint64_t ino) {
    return (uint32_t)(((ino ^ (volume >> 6)) * 0x9e3779b97f4a7c15ull) >> 54) % PAGECACHE_FILES;
}

struct pagecache_file *pagecache_find(struct pagecache *c, uint64_t volume, uint64_t ino) {
    for (uint32_t at = ino != 0 ? c->bucket[bucket_of(volume, ino)] : 0u; at != 0u; at = c->file[at - 1u].chain) {
        if (c->file[at - 1u].ino == ino && c->file[at - 1u].volume == volume) {
            return &c->file[at - 1u];
        }
    }
    return NULL;
}

/* A record that has just been given its volume and inode, into its bucket. */
static void into_its_bucket(struct pagecache *c, struct pagecache_file *f) {
    uint16_t *first = &c->bucket[bucket_of(f->volume, f->ino)];
    f->chain = *first;
    *first = (uint16_t)(f - c->file + 1);
}

/* A record about to be freed, out of its bucket. */
static void out_of_its_bucket(struct pagecache *c, struct pagecache_file *f) {
    uint16_t *link = &c->bucket[bucket_of(f->volume, f->ino)];
    uint16_t me = (uint16_t)(f - c->file + 1);
    while (*link != 0u && *link != me) {
        link = &c->file[*link - 1u].chain;
    }
    if (*link == me) {
        *link = f->chain;
    }
}

/* Whether the filesystem has all of an idle file: nothing to write, nobody inside. */
static bool settled(const struct pagecache_file *f) {
    return f->refs == 0 && f->users == 0 && !f->busy && f->dirty == 0 && f->storers == 0 &&
           f->size == f->disk_size && f->disk_valid == f->disk_size;
}

/* Empties a record: its pages and tables given back. */
static void forget(struct pagecache *c, struct pagecache_file *f) {
    drop_from(c, f, 0);
    for (uint32_t i = 0; i < f->nchunks; i++) {
        if (f->chunk[i] != NULL) {
            c->ports.table_free(c->ports.self, f->chunk[i]);
        }
    }
    if (f->chunk != NULL) {
        c->ports.table_free(c->ports.self, f->chunk);
    }
    out_of_its_bucket(c, f);
    c->free_hint = (uint32_t)(f - c->file);
    *f = (struct pagecache_file){0};
}

/* A record for a new file: a free one, else the settled one used longest ago. */
static struct pagecache_file *free_record(struct pagecache *c) {
    struct pagecache_file *oldest = NULL;
    if (c->free_hint < c->top && c->file[c->free_hint].ino == 0 && c->file[c->free_hint].users == 0) {
        return &c->file[c->free_hint]; /* freed a moment ago: no walk of the table */
    }
    for (uint32_t i = 0; i < PAGECACHE_FILES; i++) {
        struct pagecache_file *f = &c->file[i];
        if (f->ino == 0 && f->users == 0) {
            c->top = i + 1u > c->top ? i + 1u : c->top;
            return f;
        }
        if (settled(f) && (oldest == NULL || f->used < oldest->used)) {
            oldest = f;
        }
    }
    if (oldest != NULL) {
        forget(c, oldest);
    }
    return oldest;
}

int pagecache_hold(struct pagecache *c, uint64_t volume, uint64_t ino, uint64_t disk_size,
                   struct pagecache_file **out) {
    struct pagecache_file *f = pagecache_find(c, volume, ino);
    if (f == NULL) {
        f = ino != 0 ? free_record(c) : NULL;
        if (f == NULL) {
            return ino != 0 ? KERR_NOMEM : KERR_INVAL;
        }
        *f = (struct pagecache_file){.volume = volume, .ino = ino, .size = disk_size,
                                     .disk_size = disk_size, .disk_valid = disk_size};
        into_its_bucket(c, f);
    }
    f->refs++;
    f->used = ++c->clock;
    *out = f;
    return KERR_OK;
}

int pagecache_release(struct pagecache *c, struct pagecache_file *f) {
    (void)c;
    if (f->refs > 0) {
        f->refs--;
    }
    return KERR_OK;
}

int pagecache_size(struct pagecache *c, struct pagecache_file *f, uint64_t *size) {
    int rc = refreshed(c, f);
    *size = f->size;
    return rc;
}

int32_t pagecache_read(struct pagecache *c, struct pagecache_file *f, uint64_t off, uint8_t *buf, uint32_t n) {
    uint32_t done = 0;
    int rc = refreshed(c, f);
    if (rc != KERR_OK || off >= f->size) {
        return rc;
    }
    n = f->size - off < n ? (uint32_t)(f->size - off) : n;
    while (done < n) {
        uint32_t in = (uint32_t)((off + done) % PAGECACHE_PAGE);
        uint32_t take = PAGECACHE_PAGE - in < n - done ? PAGECACHE_PAGE - in : n - done;
        uint64_t *entry = NULL;
        rc = present(c, f, (off + done) / PAGECACHE_PAGE, true, &entry);
        if (rc != KERR_OK) {
            return rc;
        }
        copy(buf + done, bytes_of(c, *entry) + in, take);
        done += take;
    }
    return (int32_t)done;
}

/* One piece of a read handed to the taker: KERR_OK, an error, or KERR_AGAIN when making the taker ready
 * took the page away (its memory was wanted) and the piece must be looked for again. */
static int hand_a_piece(struct pagecache *c, struct pagecache_file *f, uint64_t at, uint32_t done, uint32_t take,
                        const struct pagecache_taker *to) {
    uint64_t *entry = NULL, was;
    const uint64_t *now;
    int rc = present(c, f, at / PAGECACHE_PAGE, true, &entry);
    if (rc != KERR_OK) {
        return rc;
    }
    was = *entry & ~FLAGS;
    rc = to->ready(to->self, done, take);
    if (rc != KERR_OK) {
        return rc;
    }
    now = entry_of(f, at / PAGECACHE_PAGE);
    if (now == NULL || (*now & ~FLAGS) != was) {
        return KERR_AGAIN;
    }
    to->take(to->self, done, bytes_of(c, was) + at % PAGECACHE_PAGE, take);
    return KERR_OK;
}

int32_t pagecache_read_to(struct pagecache *c, struct pagecache_file *f, uint64_t off, uint32_t n,
                          const struct pagecache_taker *to) {
    uint32_t done = 0, again = 0;
    int rc = refreshed(c, f);
    if (rc != KERR_OK || off >= f->size) {
        return rc;
    }
    n = f->size - off < n ? (uint32_t)(f->size - off) : n;
    while (done < n) {
        uint32_t in = (uint32_t)((off + done) % PAGECACHE_PAGE);
        uint32_t take = PAGECACHE_PAGE - in < n - done ? PAGECACHE_PAGE - in : n - done;
        rc = hand_a_piece(c, f, off + done, done, take, to);
        if (rc == KERR_AGAIN && ++again < 64u) {
            continue;
        }
        if (rc != KERR_OK) {
            return done != 0 && rc != KERR_AGAIN ? (int32_t)done : rc;
        }
        done += take;
    }
    return (int32_t)done;
}

int32_t pagecache_write(struct pagecache *c, struct pagecache_file *f, uint64_t off, const uint8_t *buf,
                        uint32_t n) {
    uint32_t done = 0;
    int rc = refreshed(c, f);
    while (rc == KERR_OK && done < n) {
        uint32_t in = (uint32_t)((off + done) % PAGECACHE_PAGE);
        uint32_t take = PAGECACHE_PAGE - in < n - done ? PAGECACHE_PAGE - in : n - done;
        uint64_t *entry = NULL;
        /* A page written whole needs nothing of what the filesystem has. */
        rc = present(c, f, (off + done) / PAGECACHE_PAGE, take != PAGECACHE_PAGE, &entry);
        if (rc == KERR_OK) {
            copy(bytes_of(c, *entry) + in, buf + done, take);
            mark_dirty(c, f, (off + done) / PAGECACHE_PAGE, entry);
            done += take;
            f->size = off + done > f->size ? off + done : f->size;
        }
    }
    return rc != KERR_OK ? rc : (int32_t)n;
}

int pagecache_truncate(struct pagecache *c, struct pagecache_file *f, uint64_t size) {
    int rc;
    enter(c, f);
    rc = refresh(c, f);
    if (rc == KERR_OK && size < f->size) {
        uint64_t *last = entry_of(f, size / PAGECACHE_PAGE);
        drop_from(c, f, (size + PAGECACHE_PAGE - 1u) / PAGECACHE_PAGE);
        for (uint32_t i = (uint32_t)(size % PAGECACHE_PAGE); i != 0 && last != NULL && *last != 0 && i < PAGECACHE_PAGE; i++) {
            bytes_of(c, *last)[i] = 0;
        }
        f->disk_valid = size < f->disk_valid ? size : f->disk_valid;
    }
    f->size = rc == KERR_OK ? size : f->size;
    leave(c, f);
    return rc;
}

int pagecache_page(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint64_t *token) {
    uint64_t *entry = NULL;
    int rc = refreshed(c, f);
    rc = rc != KERR_OK ? rc : present(c, f, page, true, &entry);
    if (rc == KERR_OK) {
        *entry |= PINNED;
        *token = *entry & ~FLAGS;
    }
    return rc;
}

/* With the file entered: the dirty pages from `page` on, as long as they
 * follow one another and up to `max`, copied into `buf` and marked as being
 * written (clean, and not to be freed): how many. With `stored`, every
 * present page counts as dirty. */
static uint32_t take_run(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint8_t *buf,
                         uint32_t max, bool stored) {
    uint32_t n = 0;
    while (n < max && (page + n) * PAGECACHE_PAGE < f->size) {
        uint64_t *entry = entry_of(f, page + n);
        if (entry == NULL || *entry == 0 || ((*entry & DIRTY) == 0 && !stored)) {
            break;
        }
        copy(buf + (uint64_t)n * PAGECACHE_PAGE, bytes_of(c, *entry), PAGECACHE_PAGE);
        mark_clean(c, f, entry); /* before the write: a store during it makes the page dirty again */
        *entry |= WRITEBACK;
        n++;
    }
    return n;
}

/* The run's pages may be freed again, and are dirty again when it was not written. */
static void end_run(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint32_t n, bool written) {
    for (uint32_t i = 0; i < n; i++) {
        uint64_t *entry = entry_of(f, page + i);
        if (entry != NULL && *entry != 0) {
            *entry &= ~WRITEBACK;
            if (!written) {
                mark_dirty(c, f, page + i, entry);
            }
        }
    }
}

/* One run to the filesystem, in one call: n pages from `page`, cut at the
 * file's end. */
static int write_run(struct pagecache *c, struct pagecache_file *f, uint64_t page, uint32_t n,
                     const uint8_t *buf) {
    uint64_t off = page * PAGECACHE_PAGE, len = (uint64_t)n * PAGECACHE_PAGE;
    int rc;
    len = f->size - off < len ? f->size - off : len;
    rc = c->ports.write(c->ports.self, f->volume, f->ino, off, buf, (uint32_t)len);
    end_run(c, f, page, n, rc == KERR_OK);
    if (rc == KERR_OK) {
        f->disk_size = off + len > f->disk_size ? off + len : f->disk_size;
        c->written += n;
    }
    return rc;
}

/* A dirty page past the file's end (a truncate raced a write) is nobody's. */
static void forget_dirt_past_the_end(struct pagecache *c, struct pagecache_file *f, uint64_t page) {
    uint64_t *entry = entry_of(f, page);
    if (entry != NULL && *entry != 0 && page * PAGECACHE_PAGE >= f->size) {
        mark_clean(c, f, entry);
    }
}

/* With the file entered: every dirty page (every page at all with `stored`:
 * a mapping may have stored into any) to the filesystem, **in runs**: one
 * call a page was one transaction a page, 4,096 of them for 16 MiB, and the
 * filesystem's 64-block cache wrote its log to the device for nearly each.
 *
 * **From the lowest page that may be dirty, and no further than the last
 * one that is** (2026-12-26). It looked at every page of the file from its
 * first: a writer past the limit on dirty memory flushes its own file at
 * every `write`, and for a file of a gigabyte that was 262,144 entries read,
 * 9 ms with the kernel lock, each time. A page dirtied while this runs
 * lowers `dirty_from` again, for the next flush. */
static int write_dirty(struct pagecache *c, struct pagecache_file *f, bool stored) {
    uint8_t *buf = c->ports.table_new(c->ports.self, PAGECACHE_RUN * PAGECACHE_PAGE);
    uint64_t pages = (uint64_t)f->nchunks * PAGECACHE_CHUNK;
    uint64_t from = stored ? 0u : f->dirty_from;
    int rc = buf == NULL ? KERR_NOMEM : KERR_OK;
    f->dirty_from = rc == KERR_OK ? UINT64_MAX : f->dirty_from;
    for (uint64_t page = from; rc == KERR_OK && page < pages && (stored || f->dirty != 0); page++) {
        uint32_t n;
        if (f->chunk[page / PAGECACHE_CHUNK] == NULL) {
            page |= PAGECACHE_CHUNK - 1u; /* a table never made: on to the next */
            continue;
        }
        n = take_run(c, f, page, buf, PAGECACHE_RUN, stored);
        if (n == 0) {
            forget_dirt_past_the_end(c, f, page);
            continue;
        }
        rc = write_run(c, f, page, n, buf);
        page += n - 1u;
    }
    if (buf != NULL) {
        c->ports.table_free(c->ports.self, buf);
    }
    return rc;
}

/* With the file entered: the filesystem made to agree with the cache: cut to
 * what is still the file's, the dirty pages, then the length. */
static int flush_entered(struct pagecache *c, struct pagecache_file *f, bool stored) {
    int rc = KERR_OK;
    if (f->stale) {
        return KERR_OK; /* changed behind the cache: nothing here is the file's any more */
    }
    if (f->disk_valid < f->disk_size) {
        rc = c->ports.truncate(c->ports.self, f->volume, f->ino, f->disk_valid);
        f->disk_size = rc == KERR_OK ? f->disk_valid : f->disk_size;
    }
    rc = rc != KERR_OK ? rc : write_dirty(c, f, stored && f->storers != 0);
    if (rc == KERR_OK) {
        f->disk_valid = f->disk_size; /* what lies between is a hole there and absent pages here: zeroes both */
    }
    if (rc == KERR_OK && f->disk_size != f->size) {
        rc = c->ports.truncate(c->ports.self, f->volume, f->ino, f->size);
        f->disk_size = f->disk_valid = rc == KERR_OK ? f->size : f->disk_size;
    }
    return rc;
}

/* Whether the filesystem lacks something of the file. */
static bool behind(const struct pagecache_file *f) {
    return f->ino != 0 && !f->stale &&
           (f->dirty != 0 || f->size != f->disk_size || f->disk_valid != f->disk_size);
}

bool pagecache_any_behind(const struct pagecache *c) {
    for (uint32_t i = 0; i < c->top; i++) {
        if (behind(&c->file[i])) {
            return true;
        }
    }
    return false;
}

int pagecache_flush(struct pagecache *c, struct pagecache_file *f, bool stored) {
    int rc;
    if (!behind(f) && !(stored && f->storers != 0 && f->ino != 0 && !f->stale)) {
        return KERR_OK;
    }
    enter(c, f);
    rc = flush_entered(c, f, stored);
    leave(c, f);
    return rc;
}

int pagecache_flush_all(struct pagecache *c, bool stored) {
    int first = KERR_OK;
    for (uint32_t i = 0; i < c->top; i++) {
        int rc = pagecache_flush(c, &c->file[i], stored);
        first = first == KERR_OK ? rc : first;
    }
    return first;
}

void pagecache_invalidate(struct pagecache *c, uint64_t volume, uint64_t ino) {
    struct pagecache_file *f = pagecache_find(c, volume, ino);
    if (f == NULL) {
        return;
    }
    enter(c, f);
    (void)flush_entered(c, f, true); /* what programs wrote is the file's before the change */
    drop_from(c, f, 0);
    f->stale = true;
    leave(c, f);
}

void pagecache_discard(struct pagecache *c, uint64_t volume, uint64_t ino) {
    struct pagecache_file *f = pagecache_find(c, volume, ino);
    if (f == NULL) {
        return;
    }
    enter(c, f); /* a flush in progress ends first */
    drop_from(c, f, 0);
    f->size = f->disk_size = f->disk_valid = 0;
    f->stale = true; /* whoever still waits asks the filesystem, which says the file is gone */
    leave(c, f);
    if (f->refs == 0 && f->users == 0) {
        forget(c, f);
    }
}

void pagecache_forget_volume(struct pagecache *c, uint64_t volume) {
    for (uint32_t i = 0; i < c->top; i++) {
        struct pagecache_file *f = &c->file[i];
        if (f->ino != 0 && (volume == 0 || f->volume == volume) && f->refs == 0) {
            (void)pagecache_flush(c, f, true);
            if (f->users == 0 && !f->busy) {
                forget(c, f);
            }
        }
    }
}

/* Frees the clean pages of one file that nobody else uses: how many. */
static uint32_t shrink_file(struct pagecache *c, struct pagecache_file *f, uint32_t want) {
    /* A page given to a mapping is kept while anybody holds the file: an idle
     * file has no mapping left. */
    uint64_t keep = f->refs != 0 ? FLAGS : (DIRTY | WRITEBACK);
    uint32_t freed = 0;
    for (uint32_t chunk = 0; freed < want && chunk < f->nchunks; chunk++) {
        for (uint32_t i = 0; freed < want && f->chunk[chunk] != NULL && i < PAGECACHE_CHUNK; i++) {
            uint64_t *entry = &f->chunk[chunk][i];
            if (*entry != 0 && (*entry & keep) == 0 && !c->ports.page_shared(c->ports.self, *entry & ~FLAGS)) {
                drop_page(c, f, entry);
                freed++;
            }
        }
    }
    c->evicted += freed;
    return freed;
}

bool pagecache_peek(const struct pagecache_file *f, uint64_t page, uint64_t *token) {
    const uint64_t *entry = entry_of(f, page);
    if (entry == NULL || *entry == 0) {
        return false;
    }
    *token = *entry & ~FLAGS;
    return true;
}

uint32_t pagecache_shrink(struct pagecache *c, uint32_t want) {
    uint32_t freed = 0;
    /* Idle files first, then the held ones; within each, the least recently
     * used would be better and costs a sort: the table's order for now. */
    for (uint32_t held = 0; held < 2u && freed < want; held++) {
        for (uint32_t i = 0; i < c->top && freed < want; i++) {
            struct pagecache_file *f = &c->file[i];
            if (f->ino != 0 && !f->busy && (f->refs != 0) == (held != 0)) {
                freed += shrink_file(c, f, want - freed);
            }
        }
    }
    return freed;
}
