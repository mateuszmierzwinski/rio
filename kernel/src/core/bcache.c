#include "core/bytes.h"
#include "core/bcache.h"

#include <stddef.h>

#include "core/errno.h"

static void copy_bytes(void *dst, const void *src, uint32_t n) {
    (void)memmove(dst, src, n);
}

static bool device_is_usable(const struct blockdev *dev) {
    return dev != NULL && dev->block_size >= 512u && (dev->block_size & (dev->block_size - 1u)) == 0;
}

/* Clears the cache record in place (it is too large for a stack) and gives
 * each slot of `slots` its block of `mem`. */
static void set_up(struct bcache *c, const struct blockdev *dev, uint8_t *mem, struct bbuf *slots,
                   uint32_t nslots) {
    uint8_t *bytes = (uint8_t *)c;
    for (uint64_t i = 0; i < sizeof *c; i++) {
        bytes[i] = 0;
    }
    c->dev = dev;
    c->nslots = nslots;
    c->slots = slots != NULL ? slots : c->own;
    for (uint32_t i = 0; i < nslots; i++) {
        c->slots[i] = (struct bbuf){.data = mem + (uint64_t)i * dev->block_size, .owner = c};
    }
}

int bcache_init(struct bcache *c, const struct blockdev *dev, void *mem, uint32_t nslots) {
    if (!device_is_usable(dev) || mem == NULL || nslots == 0 || nslots > BCACHE_MAX_SLOTS) {
        return KERR_INVAL;
    }
    set_up(c, dev, mem, NULL, nslots);
    return KERR_OK;
}

/* Twice as many buckets as slots, a power of two: chains stay about one long. */
static uint32_t buckets_for(uint32_t nslots) {
    uint32_t n = 64u;
    while (n < 2u * nslots) {
        n *= 2u;
    }
    return n;
}

uint32_t bcache_table_bytes(uint32_t nslots) {
    return nslots * (uint32_t)sizeof(struct bbuf) + buckets_for(nslots) * (uint32_t)sizeof(uint32_t);
}

int bcache_init_large(struct bcache *c, const struct blockdev *dev, void *mem, uint32_t nslots, void *table) {
    if (!device_is_usable(dev) || mem == NULL || table == NULL || nslots == 0 || nslots > BCACHE_LARGE_MAX) {
        return KERR_INVAL;
    }
    set_up(c, dev, mem, table, nslots);
    c->buckets = (uint32_t *)((struct bbuf *)table + nslots);
    c->nbuckets = buckets_for(nslots);
    for (uint32_t i = 0; i < c->nbuckets; i++) {
        c->buckets[i] = 0;
    }
    return KERR_OK;
}

/* A block number's bucket. */
static uint32_t *bucket_of(struct bcache *c, uint64_t lba) {
    return &c->buckets[(uint32_t)((lba * 0x9e3779b97f4a7c15ull) >> 40) & (c->nbuckets - 1u)];
}

/* Puts a slot into the index under its block number; nothing in a cache
 * without one. */
static void chain(struct bcache *c, struct bbuf *b) {
    uint32_t *head;
    if (c->buckets == NULL) {
        return;
    }
    head = bucket_of(c, b->lba);
    b->chain = *head;
    b->chained = true;
    *head = (uint32_t)(b - c->slots) + 1u;
}

/* Takes a slot out of the index: it is about to hold another block, or none. */
static void unchain(struct bcache *c, struct bbuf *b) {
    uint32_t *link;
    if (c->buckets == NULL || !b->chained) {
        return;
    }
    link = bucket_of(c, b->lba);
    while (*link != 0 && &c->slots[*link - 1u] != b) {
        link = &c->slots[*link - 1u].chain;
    }
    if (*link != 0) {
        *link = b->chain;
    }
    b->chained = false;
    b->chain = 0;
}

/* Marks a slot dirty or clean, and keeps the list of dirty slots: in at the
 * head, out from wherever it is. Nothing if it is so already. */
static void set_dirty(struct bcache *c, struct bbuf *b, bool dirty) {
    uint32_t me = (uint32_t)(b - c->slots) + 1u;
    if (b->dirty == dirty) {
        return;
    }
    b->dirty = dirty;
    if (dirty) {
        b->dirty_prev = 0;
        b->dirty_next = c->dirty_head;
        if (c->dirty_head != 0) {
            c->slots[c->dirty_head - 1u].dirty_prev = me;
        }
        c->dirty_head = me;
        c->ndirty++;
        return;
    }
    if (b->dirty_prev != 0) {
        c->slots[b->dirty_prev - 1u].dirty_next = b->dirty_next;
    } else {
        c->dirty_head = b->dirty_next;
    }
    if (b->dirty_next != 0) {
        c->slots[b->dirty_next - 1u].dirty_prev = b->dirty_prev;
    }
    b->dirty_next = b->dirty_prev = 0;
    c->ndirty--;
}

/* The slot is no block's any more. */
static void forget(struct bcache *c, struct bbuf *b) {
    unchain(c, b);
    set_dirty(c, b, false);
    b->valid = false;
}

/* Writes one buffer out and leaves it clean — unless its holder changed it
 * while the device had it: `dirty` is cleared before the call, so a
 * `bcache_dirty` during the write survives it, and a failure puts it back. */
static int write_back(struct bcache *c, struct bbuf *b) {
    int rc;
    set_dirty(c, b, false);
    rc = c->dev->write(c->dev->self, b->lba, 1, b->data);
    if (rc != KERR_OK) {
        set_dirty(c, b, true);
        return rc;
    }
    c->writebacks++;
    return KERR_OK;
}

/* The slot holding block lba, or NULL: through the index when there is one,
 * else by looking at every slot. A slot somebody marked invalid without
 * telling the index is passed over (it leaves its chain when it is reused). */
static struct bbuf *find(struct bcache *c, uint64_t lba) {
    if (c->buckets != NULL) {
        for (uint32_t at = *bucket_of(c, lba); at != 0; at = c->slots[at - 1u].chain) {
            if (c->slots[at - 1u].valid && c->slots[at - 1u].lba == lba) {
                return &c->slots[at - 1u];
            }
        }
        return NULL;
    }
    for (uint32_t i = 0; i < c->nslots; i++) {
        if (c->slots[i].valid && c->slots[i].lba == lba) {
            return &c->slots[i];
        }
    }
    return NULL;
}

/* How many slots a search for a victim looks at before it settles for the
 * best so far: every slot of a small cache (so its victim is exactly the
 * least recently used), a window of a large one. */
#define VICTIM_WINDOW BCACHE_MAX_SLOTS

/* The least recently acquired unpinned slot of the window that starts at the
 * hand: a free one first, so a cold cache never writes anything back. The
 * window moves on past pinned slots until it holds one that is not; NULL
 * when every slot is pinned. */
static struct bbuf *victim(struct bcache *c) {
    struct bbuf *best = NULL;
    uint32_t window = c->nslots < VICTIM_WINDOW ? c->nslots : VICTIM_WINDOW;
    for (uint32_t looked = 0; looked < c->nslots && (looked < window || best == NULL); looked++) {
        struct bbuf *b = &c->slots[(c->hand + looked) % c->nslots];
        if (b->refs > 0) {
            continue;
        }
        if (!b->valid) {
            best = b;
            break;
        }
        if (best == NULL || b->used < best->used) {
            best = b;
        }
    }
    c->hand = (c->hand + window) % c->nslots;
    return best;
}

/* Writes a dirty victim back, the write-ahead range first (below). */
static int evict(struct bcache *c, struct bbuf *b);

/* A slot for block lba: the cached one, or a victim given to it — read
 * from the device when `fill` says so, left as it is when the caller is
 * about to overwrite every byte. */
static int claim(struct bcache *c, uint64_t lba, bool fill, struct bbuf **out) {
    struct bbuf *b = find(c, lba);
    int rc;
    if (!blockdev_in_range(c->dev, lba, 1)) {
        return KERR_INVAL;
    }
    if (b == NULL) {
        b = victim(c);
        if (b == NULL) {
            return KERR_NOMEM;
        }
        if (b->valid && b->dirty && (rc = evict(c, b)) != KERR_OK) {
            return rc;
        }
        forget(c, b);
        if (fill && (rc = c->dev->read(c->dev->self, lba, 1, b->data)) != KERR_OK) {
            return rc;
        }
        *b = (struct bbuf){.lba = lba, .data = b->data, .valid = true, .owner = c};
        chain(c, b);
        c->misses++;
    } else {
        c->hits++;
    }
    b->refs++;
    b->used = ++c->clock;
    *out = b;
    return KERR_OK;
}

/* `claim` under the cache's lock: the victim is chosen and filled by one
 * holder, so nobody else can pick the same slot while its read is waiting. */
/* **A block that is in the cache is handed out without the cache's lock when the lock's port says it is
 * idle and stays so** (2027-01-02, `exclusion_port.idle`): the look-up and the count are a few loads and
 * stores that never wait, and the take and give around them (two calls through the port, the holds
 * counted, a look for sleepers) were half of the 250 to 480 cycles each of some fifty blocks cost a file
 * made. Anything else (the block is not here, a port with no such promise) goes the whole way. */
static bool claim_without_the_lock(struct bcache *c, uint64_t lba, struct bbuf **out) {
    struct bbuf *b;
    if (c->lock.idle == NULL || !c->lock.idle(c->lock.self)) {
        return false;
    }
    b = find(c, lba);
    if (b == NULL) {
        return false;
    }
    c->hits++;
    b->refs++;
    b->used = ++c->clock;
    *out = b;
    return true;
}

static int claim_locked(struct bcache *c, uint64_t lba, bool fill, struct bbuf **out) {
    int rc;
    if (fill && claim_without_the_lock(c, lba, out)) {
        return KERR_OK;
    }
    exclusion_take(&c->lock);
    rc = claim(c, lba, fill, out);
    exclusion_give(&c->lock);
    return rc;
}

int bcache_get(struct bcache *c, uint64_t lba, struct bbuf **out) {
    return claim_locked(c, lba, true, out);
}

/* A block claimed without reading it, zeroed and dirty; its hook told or not. */
static int get_zeroed(struct bcache *c, uint64_t lba, struct bbuf **out, bool tell) {
    int rc = claim_locked(c, lba, false, out);
    if (rc == KERR_OK) {
        (*out)->checked_len = 0; /* another block's life: what was found in the old one says nothing */
        (*out)->owed = 0;
        (*out)->owed_parts = 0;
        (void)memset((*out)->data, 0, c->dev->block_size);
        if (tell) {
            bcache_dirty(*out);
        } else {
            bcache_dirty_untold(*out);
        }
    }
    return rc;
}

/* The slot `at` lies in and which of its parts `len` bytes there are; NULL
 * unless it is one of at most 32 equal parts of a valid block. */
static struct bbuf *part_at(const struct bcache *c, const uint8_t *at, uint32_t len, uint32_t *bit) {
    uint32_t bs = c != NULL && c->dev != NULL ? c->dev->block_size : 0;
    const uint8_t *base = bs != 0 ? c->slots[0].data : NULL;
    uint64_t off;
    struct bbuf *b;
    if (base == NULL || len == 0 || at < base || at >= base + (uint64_t)c->nslots * bs) {
        return NULL;
    }
    off = (uint64_t)(at - base);
    b = &c->slots[off / bs];
    off %= bs;
    if (!b->valid || off % len != 0 || off + len > bs || bs / len > 32u) {
        return NULL;
    }
    *bit = 1u << (off / len);
    return b;
}

bool bcache_was_checked(const struct bcache *c, const uint8_t *at, uint32_t len) {
    uint32_t bit = 0;
    const struct bbuf *b = part_at(c, at, len, &bit);
    return b != NULL && b->checked_len == len && (b->checked & bit) != 0;
}

void bcache_note_checked(struct bcache *c, const uint8_t *at, uint32_t len) {
    uint32_t bit = 0;
    struct bbuf *b = part_at(c, at, len, &bit);
    if (b != NULL) {
        b->checked = b->checked_len == len ? b->checked | bit : bit;
        b->checked_len = len;
    }
}

bool bcache_is_owed(const struct bcache *c, const uint8_t *at, uint32_t len) {
    uint32_t bit = 0;
    const struct bbuf *b = part_at(c, at, len, &bit);
    if (b == NULL) {
        return false;
    }
    return len == c->dev->block_size ? b->owed != 0 : (b->owed_part_len == len && (b->owed_parts & bit) != 0);
}

/* One of a block's equal parts left owing: only of a block that is held (`joined`), up to eight parts, all of
 * one length, and a debt that fits. */
static bool owe_a_part(const struct bcache *c, struct bbuf *b, uint32_t part, uint32_t len, uint32_t what) {
    if (!b->joined || c->dev->block_size / len > BCACHE_OWED_PARTS || what > 0xffffu ||
        (b->owed_parts != 0 && b->owed_part_len != len)) {
        return false; /* `joined`: only a block its holder has already (it will come back to pay); a part changed
                       * and then marked dirty without a word to the holder would go to the device owing */
    }
    b->owed_parts |= (uint8_t)(1u << part);
    b->owed_part_len = (uint16_t)len;
    b->owed_part_what[part] = (uint16_t)what;
    b->checked = b->checked_len == len ? b->checked | (1u << part) : 1u << part; /* its holder vouches for it until then */
    b->checked_len = len;
    return true;
}

bool bcache_owe(struct bcache *c, const uint8_t *at, uint32_t len, uint32_t what) {
    uint32_t bit = 0;
    struct bbuf *b = part_at(c, at, len, &bit);
    if (b == NULL || what == 0) {
        return false;
    }
    if (len != c->dev->block_size) {
        return owe_a_part(c, b, (uint32_t)((at - b->data) / len), len, what);
    }
    b->owed = what;
    b->checked = bit; /* its holder vouches for it until then */
    b->checked_len = len;
    return true;
}

int bcache_get_zeroed(struct bcache *c, uint64_t lba, struct bbuf **out) {
    return get_zeroed(c, lba, out, true);
}

int bcache_get_zeroed_untold(struct bcache *c, uint64_t lba, struct bbuf **out) {
    return get_zeroed(c, lba, out, false);
}

void bcache_put(struct bcache *c, struct bbuf *b) {
    (void)c;
    if (b != NULL && b->refs > 0) {
        b->refs--;
    }
}

void bcache_dirty(struct bbuf *b) {
    bcache_dirty_untold(b);
    if (b->owner != NULL && b->owner->on_dirty != NULL) {
        b->owner->on_dirty(b->owner->on_dirty_self, b);
    }
}

void bcache_dirty_untold(struct bbuf *b) {
    if (b->owner != NULL) {
        set_dirty(b->owner, b, true);
    }
}

void bcache_pin(struct bbuf *b) {
    b->refs++;
}

void bcache_set_dirty_hook(struct bcache *c, void (*on_dirty)(void *self, struct bbuf *b), void *self) {
    c->on_dirty = on_dirty;
    c->on_dirty_self = self;
}

void bcache_set_gather(struct bcache *c, void *mem, uint32_t slots) {
    c->gather = mem;
    c->gather_slots = mem != NULL ? slots : 0u;
}

void bcache_set_lock(struct bcache *c, struct exclusion_port lock) {
    c->lock = lock;
}

/* Whether the flush that runs writes block lba: all of them, unless it asks. */
static bool is_wanted(const struct bcache *c, uint64_t lba) {
    return c->wanted == NULL || c->wanted(c->wanted_self, lba);
}

/* The dirty slot holding block lba that the flush that runs writes, or NULL. */
static struct bbuf *dirty_at(struct bcache *c, uint64_t lba) {
    struct bbuf *b = find(c, lba);
    return b != NULL && b->dirty && is_wanted(c, lba) ? b : NULL;
}

/* The dirty slot with the lowest block number at or above `from`, or NULL. */
static struct bbuf *lowest_dirty_from(struct bcache *c, uint64_t from) {
    struct bbuf *best = NULL;
    for (uint32_t at = c->dirty_head; at != 0; at = c->slots[at - 1u].dirty_next) {
        struct bbuf *b = &c->slots[at - 1u];
        if (b->valid && b->lba >= from && (best == NULL || b->lba < best->lba)) {
            best = b;
        }
    }
    return best;
}

/* How many consecutive dirty blocks start at `first`, below `end`, up to the
 * gather size (1 without a gather buffer). */
static uint32_t run_length(struct bcache *c, const struct bbuf *first, uint64_t end) {
    uint32_t n = 1;
    while (n < c->gather_slots && first->lba + n < end && dirty_at(c, first->lba + n) != NULL) {
        n++;
    }
    return n;
}

/* Sets `dirty` on every cached block of [lba, lba+n) — the run a failed
 * write must leave as it found it. */
static void mark_run(struct bcache *c, uint64_t lba, uint32_t n, bool dirty) {
    for (uint32_t i = 0; i < n; i++) {
        struct bbuf *b = find(c, lba + i);
        if (b != NULL) {
            set_dirty(c, b, dirty);
        }
    }
}

/* Writes `n` consecutive dirty blocks from `lba` with one device call,
 * through the gather buffer, and leaves them clean. Cleared before the call,
 * as `write_back` does, so a block changed while the device reads the
 * gather buffer stays dirty; on failure the whole run is dirty again. */
static int write_run(struct bcache *c, uint64_t lba, uint32_t n) {
    uint32_t bs = c->dev->block_size;
    int rc;
    for (uint32_t i = 0; i < n; i++) {
        copy_bytes(c->gather + (uint64_t)i * bs, dirty_at(c, lba + i)->data, bs);
    }
    mark_run(c, lba, n, false);
    rc = c->dev->write(c->dev->self, lba, n, c->gather);
    if (rc != KERR_OK) {
        mark_run(c, lba, n, true);
        return rc;
    }
    c->writebacks += n;
    return KERR_OK;
}

/* A run that failed, block by block: what still fails **stays dirty**, as a
 * single-block flush leaves it, so nothing is dropped; the first error is
 * returned. */
static int write_singly(struct bcache *c, uint64_t lba, uint32_t n) {
    int first = KERR_OK;
    for (uint32_t i = 0; i < n; i++) {
        struct bbuf *b = dirty_at(c, lba + i);
        int rc = b != NULL ? write_back(c, b) : KERR_OK;
        first = first == KERR_OK ? rc : first;
    }
    return first;
}

/* Fills `c->lowest` with the lowest dirty block numbers in [from, hi),
 * ascending, at most a batch of them; returns how many. One look at the
 * dirty slots, and no device call while it looks. */
static uint32_t lowest_dirty_batch(struct bcache *c, uint64_t from, uint64_t hi) {
    uint32_t n = 0;
    for (uint32_t at = c->dirty_head; at != 0; at = c->slots[at - 1u].dirty_next) {
        const struct bbuf *b = &c->slots[at - 1u];
        uint32_t i;
        if (!b->valid || b->lba < from || b->lba >= hi || !is_wanted(c, b->lba) ||
            (n == BCACHE_DIRTY_BATCH && b->lba > c->lowest[n - 1u])) {
            continue;
        }
        n += n < BCACHE_DIRTY_BATCH ? 1u : 0u; /* full: the highest falls out */
        for (i = n - 1u; i > 0 && c->lowest[i - 1u] > b->lba; i--) {
            c->lowest[i] = c->lowest[i - 1u];
        }
        c->lowest[i] = b->lba;
    }
    return n;
}

/* The run of dirty blocks that starts at `lba`, written; how long it was. */
static uint32_t flush_one_run(struct bcache *c, uint64_t lba, uint64_t hi, int *first) {
    uint32_t n = run_length(c, dirty_at(c, lba), hi);
    int rc = n > 1u ? write_run(c, lba, n) : KERR_IO;
    if (rc != KERR_OK) {
        rc = write_singly(c, lba, n);
    }
    *first = *first == KERR_OK ? rc : *first;
    return n;
}

/* Every dirty block in [lo, hi) written back, consecutive ones together
 * when there is a gather buffer, in block order; each run is visited once,
 * so a failing one is not retried here. A single block goes out on its own.
 * The dirty blocks are found a batch at a time: a block of the batch that an
 * earlier run took with it, or that is clean by now, is passed over. */
static int flush_runs(struct bcache *c, uint64_t lo, uint64_t hi) {
    int first = KERR_OK;
    uint64_t from = lo;
    uint32_t found;
    while ((found = lowest_dirty_batch(c, from, hi)) != 0) {
        uint64_t last = c->lowest[found - 1u];
        for (uint32_t i = 0; i < found; i++) {
            uint64_t lba = c->lowest[i];
            if (lba >= from && dirty_at(c, lba) != NULL) {
                from = lba + flush_one_run(c, lba, hi, &first);
            }
        }
        from = from > last ? from : last + 1u;
        if (found < BCACHE_DIRTY_BATCH) {
            break;
        }
    }
    return first;
}

/* True when a block in [lo, hi) is dirty. */
static bool dirty_in(struct bcache *c, uint64_t lo, uint64_t hi) {
    const struct bbuf *b = lowest_dirty_from(c, lo);
    return b != NULL && b->lba < hi;
}

/* True when lba is inside the write-ahead range. */
static bool in_ahead(const struct bcache *c, uint64_t lba) {
    return c->ahead_count != 0 && lba - c->ahead_lba < c->ahead_count;
}

/* `bcache_flush_range` with the lock already held: the eviction path's
 * write-ahead flush runs inside a `claim` that holds it. */
static int flush_range(struct bcache *c, uint64_t lba, uint64_t count) {
    int rc;
    if (count == 0 || count > UINT32_MAX || !blockdev_in_range(c->dev, lba, (uint32_t)count)) {
        return KERR_INVAL;
    }
    rc = flush_runs(c, lba, lba + count);
    return rc != KERR_OK || c->dev->read_only ? rc : c->dev->flush(c->dev->self);
}

/* The write-ahead range's dirty blocks, and a device flush after them —
 * nothing at all when none is dirty, so a cache without a journal's
 * blocks pending pays no extra device flush. */
static int flush_ahead(struct bcache *c) {
    if (c->ahead_count == 0 || !dirty_in(c, c->ahead_lba, c->ahead_lba + c->ahead_count)) {
        return KERR_OK;
    }
    return flush_range(c, c->ahead_lba, c->ahead_count);
}

/* Writes back a dirty victim; one outside the write-ahead range waits for
 * that range to be on the device first, which is what keeps a journal's
 * records ahead of the blocks they describe when eviction does the writing. */
static int evict(struct bcache *c, struct bbuf *b) {
    int rc = in_ahead(c, b->lba) ? KERR_OK : flush_ahead(c);
    return rc != KERR_OK ? rc : write_back(c, b);
}

void bcache_counts(const struct bcache *c, struct bcache_counts *out) {
    *out = (struct bcache_counts){.slots = c->nslots, .hits = c->hits, .misses = c->misses,
                                  .writebacks = c->writebacks, .direct_blocks = c->direct_blocks};
    for (uint32_t i = 0; c->dev != NULL && i < c->nslots; i++) {
        out->valid += c->slots[i].valid ? 1u : 0u;
        out->dirty += c->slots[i].valid && c->slots[i].dirty ? 1u : 0u;
    }
}

uint64_t bcache_dirty_bytes(const struct bcache *c) {
    uint64_t n = 0;
    for (uint32_t at = c->dev != NULL ? c->dirty_head : 0; at != 0; at = c->slots[at - 1u].dirty_next) {
        n += c->slots[at - 1u].valid ? c->dev->block_size : 0u;
    }
    return n;
}

int bcache_flush_range(struct bcache *c, uint64_t lba, uint64_t count) {
    int rc;
    exclusion_take(&c->lock);
    rc = flush_range(c, lba, count);
    exclusion_give(&c->lock);
    return rc;
}

int bcache_write_where(struct bcache *c, bool (*wanted)(void *self, uint64_t lba), void *self) {
    int rc;
    exclusion_take(&c->lock);
    c->wanted = wanted;
    c->wanted_self = self;
    rc = flush_runs(c, 0, UINT64_MAX);
    c->wanted = NULL;
    exclusion_give(&c->lock);
    return rc;
}

void bcache_set_write_ahead(struct bcache *c, uint64_t lba, uint64_t count) {
    exclusion_take(&c->lock);
    c->ahead_lba = lba;
    c->ahead_count = count;
    exclusion_give(&c->lock);
}

/* `bcache_flush` with the lock held. */
static int flush_all(struct bcache *c) {
    int first = flush_ahead(c);
    if (first != KERR_OK) {
        return first; /* the journal is not on the device: nothing it covers may go */
    }
    first = flush_runs(c, 0, UINT64_MAX);
    return first != KERR_OK || c->dev->read_only ? first : c->dev->flush(c->dev->self);
}

int bcache_flush(struct bcache *c) {
    int rc;
    exclusion_take(&c->lock);
    rc = flush_all(c);
    exclusion_give(&c->lock);
    return rc;
}

void bcache_lose_what_is_dirty(struct bcache *c) {
    exclusion_take(&c->lock);
    while (c->dirty_head != 0) {
        forget(c, &c->slots[c->dirty_head - 1u]);
    }
    exclusion_give(&c->lock);
}

void bcache_invalidate(struct bcache *c) {
    exclusion_take(&c->lock);
    for (uint32_t i = 0; i < c->nslots; i++) {
        if (c->slots[i].refs == 0 && !c->slots[i].dirty) {
            forget(c, &c->slots[i]);
        }
    }
    exclusion_give(&c->lock);
}

/* True when a buffer in [lba, lba+count) is in use. */
static bool busy_in(const struct bcache *c, uint64_t lba, uint32_t count) {
    for (uint32_t i = 0; i < c->nslots; i++) {
        const struct bbuf *b = &c->slots[i];
        if (b->valid && b->lba - lba < count && (b->dirty || b->refs != 0)) {
            return true;
        }
    }
    return false;
}

/* `bcache_discard` with the lock held: the busy test, the forgetting and the
 * device call are one step, so no block can be claimed in between. */
static int discard(struct bcache *c, uint64_t lba, uint32_t count) {
    if (c->dev->discard == NULL || c->dev->read_only) {
        return KERR_NOTSUP;
    }
    if (!blockdev_in_range(c->dev, lba, count)) {
        return KERR_INVAL;
    }
    if (busy_in(c, lba, count)) {
        return KERR_BUSY;
    }
    for (uint32_t i = 0; i < c->nslots; i++) {
        if (c->slots[i].valid && c->slots[i].lba - lba < count) {
            forget(c, &c->slots[i]);
        }
    }
    return c->dev->discard(c->dev->self, lba, count);
}

int bcache_discard(struct bcache *c, uint64_t lba, uint32_t count) {
    int rc;
    exclusion_take(&c->lock);
    rc = discard(c, lba, count);
    exclusion_give(&c->lock);
    return rc;
}

/* True when [off, off+n) is inside the device. */
static bool byte_range_ok(const struct blockdev *d, uint64_t off, uint32_t n) {
    uint64_t bytes = d->blocks * d->block_size;
    return n == 0 || (off <= bytes && n <= bytes - off);
}

/* One block's worth of a byte range: copies in the given direction and
 * marks the buffer dirty when writing. */
/* One block's part of a transfer. **A write of a whole block reads nothing
 * first**: it was read only to be overwritten, which made every page of a
 * swap file or a hibernation image two transfers (3 MB/s for a 4 GiB file,
 * 2026-12-21). A partial write still reads, to keep the rest of the block. */
static int transfer_one(struct bcache *c, uint64_t off, uint8_t *buf, uint32_t n, bool write) {
    uint32_t bs = c->dev->block_size;
    uint32_t at = (uint32_t)(off % bs);
    struct bbuf *b;
    int rc = claim(c, off / bs, !(write && at == 0u && n == bs), &b);
    if (rc != KERR_OK) {
        return rc;
    }
    if (write) {
        copy_bytes(b->data + at, buf, n);
        bcache_dirty(b);
    } else {
        copy_bytes(buf, b->data + at, n);
    }
    bcache_put(c, b);
    return KERR_OK;
}

void bcache_set_direct_runs(struct bcache *c, bool on) {
    c->direct_runs = on;
}

/* How many whole blocks from byte `off`, of the `n` bytes still to move, go
 * to or from the device together and stay out of the cache: none of them is
 * in it and they fit the gather buffer (one alone too: kept out, it does
 * not push a filesystem's own blocks out of a small cache). 0 when the
 * cache was not told to (`bcache_set_direct_runs`), keeps a write-ahead
 * range (a write here would overtake it), or `off` is inside a block. */
static uint32_t direct_run(struct bcache *c, uint64_t off, uint32_t n) {
    uint32_t bs = c->dev->block_size, run = 0;
    if (!c->direct_runs || c->gather == NULL || c->ahead_count != 0 || off % bs != 0) {
        return 0;
    }
    while (run < c->gather_slots && (uint64_t)(run + 1u) * bs <= n && find(c, off / bs + run) == NULL) {
        run++;
    }
    return run;
}

/* `blocks` whole blocks moved with one device call, through the gather
 * buffer (a caller's buffer may be anywhere; a device wants the cache's). */
static int transfer_run(struct bcache *c, uint64_t lba, uint8_t *buf, uint32_t blocks, bool write) {
    uint32_t bytes = blocks * c->dev->block_size;
    int rc;
    if (write) {
        copy_bytes(c->gather, buf, bytes);
        rc = c->dev->write(c->dev->self, lba, blocks, c->gather);
    } else {
        rc = c->dev->read(c->dev->self, lba, blocks, c->gather);
        if (rc == KERR_OK) {
            copy_bytes(buf, c->gather, bytes);
        }
    }
    c->direct_blocks += rc == KERR_OK ? blocks : 0u;
    return rc;
}

/* The shared walk behind bcache_pread and bcache_pwrite (Rule 5.1): one
 * block at a time, because the first and last may be partial; a run of whole
 * blocks at once where the cache was told to (`direct_run`). */
static int transfer(struct bcache *c, uint64_t off, void *buf, uint32_t n, bool write) {
    uint8_t *at = buf;
    uint32_t bs = c->dev->block_size;
    if (!byte_range_ok(c->dev, off, n)) {
        return KERR_INVAL;
    }
    if (write && c->dev->read_only) {
        return KERR_ROFS;
    }
    while (n > 0) {
        uint32_t chunk = bs - (uint32_t)(off % bs), run = direct_run(c, off, n);
        int rc;
        chunk = run != 0 ? run * bs : (chunk < n ? chunk : n);
        rc = run != 0 ? transfer_run(c, off / bs, at, run, write) : transfer_one(c, off, at, chunk, write);
        if (rc != KERR_OK) {
            return rc;
        }
        off += chunk;
        at += chunk;
        n -= chunk;
    }
    return KERR_OK;
}

/* `transfer` under the lock, so a byte range is read or written in one hold
 * — a swap page is never half one writer's and half another's. */
static int transfer_locked(struct bcache *c, uint64_t off, void *buf, uint32_t n, bool write) {
    int rc;
    exclusion_take(&c->lock);
    rc = transfer(c, off, buf, n, write);
    exclusion_give(&c->lock);
    return rc;
}

int bcache_pread(struct bcache *c, uint64_t off, void *buf, uint32_t n) {
    return transfer_locked(c, off, buf, n, false);
}

int bcache_pwrite(struct bcache *c, uint64_t off, const void *buf, uint32_t n) {
    return transfer_locked(c, off, (void *)(uintptr_t)buf, n, true);
}
