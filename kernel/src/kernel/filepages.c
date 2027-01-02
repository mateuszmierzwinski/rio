/* filepages — see filepages.h. */
#include "kernel/filepages.h"

#include "kernel/fschange.h"
#include "kernel/kcost.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/pagecache.h"
#include "kernel/klock.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"

static int filepages_flush_all(void); /* below; used before it */

static struct pagecache cache;
static bool through;
static uint64_t flushes, checkpoints, log_forces, flush_errors;

/* ── the ports ─────────────────────────────────────────────────────────── */

static int page_new(void *self, uint64_t *token) {
    phys_t frame = 0;
    int rc = mem_alloc_zeroed_user_page(&frame);
    (void)self;
    *token = frame;
    return rc;
}

static void page_free(void *self, uint64_t token) {
    (void)self;
    (void)mem_free_pages((phys_t)token, 1);
}

static uint8_t *page_bytes(void *self, uint64_t token) {
    (void)self;
    return (uint8_t *)mmu_phys_to_virt((phys_t)token);
}

static bool page_shared(void *self, uint64_t token) {
    (void)self;
    return mem_page_shares((phys_t)token) > 1u;
}

/* **A table of one page is one page frame** (2027-01-02): the heap puts its header before a block, so a
 * table of exactly a page was a run of two frames, looked for and zeroed for the first write to every new
 * file. A table from here begins on a page's boundary; one from the heap never does, which is how
 * `table_free` tells them apart. */
static void *table_new(void *self, uint32_t bytes) {
    phys_t frame = 0;
    (void)self;
    if (bytes != PAGE_SIZE) {
        return kzalloc(bytes);
    }
    if (mem_alloc_pages(1, 1, &frame) != KERR_OK) {
        return NULL;
    }
    return __builtin_memset(mmu_phys_to_virt(frame), 0, PAGE_SIZE);
}

static void table_free(void *self, void *table) {
    (void)self;
    if (((uintptr_t)table & (PAGE_SIZE - 1u)) == 0) {
        (void)mem_free_pages(mmu_virt_to_phys(table), 1);
    } else {
        kfree(table);
    }
}

static int fs_read(void *self, uint64_t volume, uint64_t ino, uint64_t off, uint8_t *buf, uint32_t len,
                   uint32_t *got) {
    (void)self;
    return xfsmount_ino_read(volume, ino, off, buf, len, got);
}

static int fs_write(void *self, uint64_t volume, uint64_t ino, uint64_t off, const uint8_t *buf, uint32_t len) {
    uint64_t doing = klock_tag_now();
    int rc;
    (void)self;
    rc = xfsmount_ino_write(volume, ino, off, buf, len);
    klock_tag(doing);
    return rc;
}

static int fs_truncate(void *self, uint64_t volume, uint64_t ino, uint64_t size) {
    (void)self;
    return xfsmount_ino_truncate(volume, ino, size);
}

static int fs_size(void *self, uint64_t volume, uint64_t ino, uint64_t *size) {
    (void)self;
    return xfsmount_ino_size(volume, ino, size);
}

static void wait_a_little(void *self) {
    (void)self;
    (void)sched_sleep_until(timer_ns() + 1000000ull);
}

static void hold(void *self, int delta) {
    (void)self;
    sched_hold(delta);
}

static const struct pagecache_ports ports = {
    .page_new = page_new, .page_free = page_free, .page_bytes = page_bytes, .page_shared = page_shared,
    .table_new = table_new, .table_free = table_free, .read = fs_read, .write = fs_write,
    .truncate = fs_truncate, .size = fs_size, .wait = wait_a_little, .hold = hold,
};

/* ── what the filesystem asks and tells ────────────────────────────────── */

static bool seen_size(uint64_t volume, uint64_t ino, uint64_t *size) {
    const struct pagecache_file *f = pagecache_find(&cache, volume, ino);
    if (f == NULL || f->stale) {
        return false;
    }
    *size = f->size;
    return true;
}

static void changing(uint64_t volume, uint64_t ino) {
    pagecache_invalidate(&cache, volume, ino);
}

/* The last name goes: nothing of the file is worth writing. Another name
 * stays: the file must have what programs wrote. */
static void removing(uint64_t volume, uint64_t ino, uint32_t nlink) {
    if (nlink <= 1u) {
        pagecache_discard(&cache, volume, ino);
    } else {
        pagecache_invalidate(&cache, volume, ino);
    }
}

static bool behind(void) {
    return pagecache_any_behind(&cache);
}

/* **What goes to the filesystem is checkpointed at once.** The hand-over
 * logs each file's new length and extents; its contents are in no log. A
 * checkpoint straight after puts both on the device together, so that a
 * power cut does not find a file with its new length and whatever the disk
 * had where its contents were to go, for longer than the checkpoint takes. */
static int to_the_device(int rc) {
    int checkpointed = KERR_OK;
    if (xfsmount_is_behind()) {
        checkpointed = xfsmount_checkpoint();
        checkpoints++;
    }
    return rc != KERR_OK ? rc : checkpointed;
}

/* A reader goes past the cache: the file as programs wrote it, on the disk. */
static void reading(uint64_t volume, uint64_t ino) {
    struct pagecache_file *f = pagecache_find(&cache, volume, ino);
    if (f != NULL && to_the_device(pagecache_flush(&cache, f, true)) != KERR_OK) {
        flush_errors++;
    }
}

static const struct xfsmount_cache_hooks hooks = {
    .size = seen_size, .changing = changing, .removing = removing, .behind = behind, .reading = reading,
    .flush_all = filepages_flush_all};

/* ── descriptors ───────────────────────────────────────────────────────── */

int filepages_open(const char *path, struct pagecache_file **out) {
    uint64_t volume = 0, ino = 0, size = 0;
    int rc = xfsmount_file_key(path, &volume, &ino, &size);
    *out = NULL;
    /* Asked of the inode too: only a regular file has pages here. */
    rc = rc != KERR_OK ? rc : xfsmount_ino_size(volume, ino, &size);
    if (rc != KERR_OK) {
        return rc == KERR_NOENT ? KERR_NOTSUP : rc;
    }
    return pagecache_hold(&cache, volume, ino, size, out);
}

int filepages_open_new(uint64_t volume, uint64_t ino, struct pagecache_file **out) {
    *out = NULL;
    return pagecache_hold(&cache, volume, ino, 0, out);
}

void filepages_close(struct pagecache_file *f) {
    if (f != NULL) {
        (void)pagecache_release(&cache, f); /* what it wrote is the flusher's to put on the disk */
    }
}

#define BOUNCE 65536u

/* **The bounce buffers are kept, not made for each call** (the Firefox investigation, 2027-01-01: a read
 * of one cached page asked the heap for a zeroed buffer, which asked the page allocator for a run, and gave it
 * back: most of the call). A few whole ones wait here; a taker that finds none asks the heap as before. They
 * are not zeroed: only what the cache or the program wrote into one is ever copied out of it. Taken and
 * given with single exchanges, so it does not matter which locks the caller holds. */
#define BOUNCES_KEPT 8u
static uint8_t *kept_bounce[BOUNCES_KEPT];
static uint64_t bounces_from_the_kept, bounces_from_the_heap;

void filepages_bounce_counts(uint64_t *kept, uint64_t *heap) {
    *kept = bounces_from_the_kept, *heap = bounces_from_the_heap;
}

static uint8_t *take_a_bounce(void) {
    for (uint32_t i = 0; i < BOUNCES_KEPT; i++) {
        uint8_t *b = __atomic_exchange_n(&kept_bounce[i], NULL, __ATOMIC_ACQ_REL);
        if (b != NULL) {
            bounces_from_the_kept++;
            return b;
        }
    }
    bounces_from_the_heap++;
    return kzalloc(BOUNCE);
}

static void give_a_bounce(uint8_t *b) {
    for (uint32_t i = 0; b != NULL && i < BOUNCES_KEPT; i++) {
        uint8_t *none = NULL;
        if (__atomic_compare_exchange_n(&kept_bounce[i], &none, b, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            return;
        }
    }
    kfree(b);
}

/* A read's destination in the program: made writable piece by piece, then filled from the page itself. */
static int program_ready(void *self, uint32_t done, uint32_t n) {
    klock_let_others_in_when_long(); /* megabytes in one call were 5 ms in one hold (K4.2) */
    return KCOST(KCOST_PREAD_READY, uspace_can_write((virt_t)(uintptr_t)self + done, n)) ? KERR_OK : KERR_FAULT;
}

static void program_takes(void *self, uint32_t done, const uint8_t *bytes, uint32_t n) {
    KCOST_VOID(KCOST_PREAD_OUT, uspace_copy_out_ready((virt_t)(uintptr_t)self + done, bytes, n));
}

/* **Copied once, from the file's page into the program's** (the file-operations work, 2027-01-01). It went
 * through a buffer of the kernel's, because making the program's pages writable may give a clean page of the
 * cache up: the cache now looks at its page again after the program's are ready (`pagecache_read_to`). A
 * page read was 7,250 cycles of which 6,600 were the two copies. */
int32_t filepages_read(struct pagecache_file *f, void *buf, uint32_t n, uint64_t off) {
    const struct pagecache_taker program = {program_ready, program_takes, buf};
    int32_t got = KCOST(KCOST_PREAD_CACHE, pagecache_read_to(&cache, f, off, n, &program));
    return got == KERR_AGAIN ? KERR_NOMEM : got;
}

/* What may wait in memory for the flusher: past it, a writer writes its own
 * file to the filesystem before it goes on, so that programs writing faster
 * than the disk takes it are slowed and memory is not filled with pages
 * nothing can give up. */
#define DIRTY_PAGES_MAX (64u * 1024u * 1024u / PAGECACHE_PAGE)

/* After a write: at once to the filesystem and the device under the control,
 * to the filesystem alone past the limit. */
static int through_now(struct pagecache_file *f) {
    if (through) {
        return filepages_sync(f);
    }
    return cache.dirty > DIRTY_PAGES_MAX ? to_the_device(pagecache_flush(&cache, f, false)) : KERR_OK;
}

int32_t filepages_write(struct pagecache_file *f, const void *buf, uint32_t n, uint64_t off) {
    fschange_note(); /* a length, a time or contents change: no kept answer of before stands */
    uint8_t *bounce = take_a_bounce();
    uint32_t done = 0;
    int32_t rc = bounce == NULL ? KERR_NOMEM : 0;
    while (rc >= 0 && done < n) {
        uint32_t chunk = n - done < BOUNCE ? n - done : BOUNCE;
        rc = uspace_copy_in(bounce, (virt_t)(uintptr_t)buf + done, chunk) == KERR_OK
                 ? pagecache_write(&cache, f, off + done, bounce, chunk)
                 : KERR_FAULT;
        done += chunk;
        klock_let_others_in_when_long();
    }
    give_a_bounce(bounce);
    rc = rc < 0 ? rc : through_now(f);
    return rc < 0 ? rc : (int32_t)n;
}

int filepages_size(struct pagecache_file *f, uint64_t *size) {
    return pagecache_size(&cache, f, size);
}

int filepages_truncate(struct pagecache_file *f, uint64_t size) {
    fschange_note(); /* a length, a time or contents change: no kept answer of before stands */
    int rc = pagecache_truncate(&cache, f, size);
    return rc != KERR_OK ? rc : through_now(f);
}

/* **An `fsync` forces the log, it does not checkpoint** (plan K6.5): what
 * went to the filesystem is on the device once the log record of its blocks
 * and its contents are, and a power cut replays the rest. Under the
 * write-through control it checkpoints, as everything does then. */
static int to_the_log(int rc) {
    int forced = KERR_OK;
    if (through) {
        return to_the_device(rc);
    }
    if (rc == KERR_OK) {
        forced = xfsmount_force_log();
        log_forces++;
    }
    return rc != KERR_OK ? rc : forced;
}

int filepages_sync(struct pagecache_file *f) {
    uint64_t doing = klock_tag_now();
    int rc;
    flushes++;
    klock_tag(KLOCK_TAG_FILE_STEP);
    rc = pagecache_flush(&cache, f, true);
    klock_tag(doing);
    return to_the_log(rc);
}

/* Everything to the filesystem: `xfsmount_flush` asks this first and
 * checkpoints after (`sync`, shutdown, hibernation). */
static int filepages_flush_all(void) {
    flushes++;
    return pagecache_flush_all(&cache, true);
}

void filepages_flush_path(const char *path) {
    uint64_t volume = 0, ino = 0, size = 0;
    struct pagecache_file *f;
    if (!pagecache_any_behind(&cache)) {
        return; /* nothing waits: no look-up to pay */
    }
    f = xfsmount_file_key(path, &volume, &ino, &size) == KERR_OK ? pagecache_find(&cache, volume, ino) : NULL;
    if (f != NULL && to_the_device(pagecache_flush(&cache, f, true)) != KERR_OK) {
        flush_errors++;
    }
}

void filepages_forget_volume(uint64_t volume) {
    pagecache_forget_volume(&cache, volume);
}

/* ── shared mappings ───────────────────────────────────────────────────── */

struct mapped {
    struct pagecache_file *f;
    bool stores;
};

static int32_t mapped_page(struct file *file, uint64_t offset, phys_t *phys) {
    const struct mapped *m = file->priv;
    uint64_t token = 0;
    if (offset % PAGECACHE_PAGE != 0 || !pagecache_peek(m->f, offset / PAGECACHE_PAGE, &token)) {
        return KERR_INVAL;
    }
    *phys = (phys_t)token;
    return KERR_OK;
}

/* The last mapping made through this file went: what it stored reaches the
 * filesystem, and the file is let go. */
static void mapped_release(struct file *file) {
    struct mapped *m = file->priv;
    if (m->stores) {
        if (to_the_device(pagecache_flush(&cache, m->f, true)) != KERR_OK) {
            flush_errors++;
        }
        m->f->storers--;
    }
    filepages_close(m->f);
    kfree(m);
}

static const struct file_ops mapped_ops = {
    .kind = "shared file",
    .release = mapped_release,
    .map_page = mapped_page,
};

/* Every page of the range present and kept, before any fault asks. */
static int pin_range(struct pagecache_file *f, uint64_t offset, uint64_t span) {
    int rc = KERR_OK;
    for (uint64_t at = offset; rc == KERR_OK && at < offset + span; at += PAGECACHE_PAGE) {
        uint64_t token = 0;
        rc = pagecache_page(&cache, f, at / PAGECACHE_PAGE, &token);
    }
    return rc;
}

int filepages_map(struct pagecache_file *f, uint64_t offset, uint64_t span, bool stores, struct file **out) {
    struct mapped *m = kzalloc(sizeof *m);
    int rc = m == NULL ? KERR_NOMEM : pin_range(f, offset, span);
    *out = rc == KERR_OK ? file_new(&mapped_ops, m, O_RDWR) : NULL;
    if (*out == NULL) {
        kfree(m);
        return rc != KERR_OK ? rc : KERR_NOMEM;
    }
    m->f = f;
    m->stores = stores;
    f->refs++; /* the mapping's own hold: it outlives the descriptor */
    f->storers += stores ? 1u : 0u;
    return KERR_OK;
}

int filepages_msync(struct file *mapped) {
    fschange_note(); /* a length, a time or contents change: no kept answer of before stands */
    const struct mapped *m = mapped->priv;
    return mapped->ops == &mapped_ops ? filepages_sync(m->f) : KERR_OK;
}

/* ── the flusher ───────────────────────────────────────────────────────── */

/* Every `FILEPAGES_FLUSH_NS`: what programs wrote to the filesystem, then
 * the filesystem's log and blocks to the device. Not what mappings stored:
 * see filepages.h. */
static void flusher(void *arg) {
    (void)arg;
    for (;;) {
        (void)sched_sleep_until(timer_ns() + FILEPAGES_FLUSH_NS);
        if (!pagecache_any_behind(&cache) && !xfsmount_is_behind()) {
            continue;
        }
        flushes++;
        if (to_the_device(pagecache_flush_all(&cache, false)) != KERR_OK) {
            flush_errors++;
        }
    }
}

int filepages_install(void) {
    pagecache_init(&cache, &ports);
    xfsmount_set_cache_hooks(&hooks);
    return sched_start_kernel_thread("filepages", flusher, NULL, 0);
}

void filepages_write_through(bool on) {
    through = on;
}

void filepages_sizes(uint64_t *held, uint64_t *dirty) {
    *held = cache.pages * PAGECACHE_PAGE;
    *dirty = cache.dirty * PAGECACHE_PAGE;
}

uint32_t filepages_shrink(uint32_t pages) {
    return pagecache_shrink(&cache, pages);
}

uint32_t filepages_report(char *out, uint32_t room) {
    uint32_t files = 0, held = 0;
    for (uint32_t i = 0; i < cache.top; i++) {
        files += cache.file[i].ino != 0 ? 1u : 0u;
        held += cache.file[i].ino != 0 && cache.file[i].refs != 0 ? 1u : 0u;
    }
    return (uint32_t)kfmt_snprintf(
        out, room,
        "files: %u\nheld: %u\npages: %llu\ndirty_pages: %llu\nread_from_memory: %llu\nread_from_disk: %llu\n"
        "pages_written: %llu\npages_evicted: %llu\nflushes: %llu\ncheckpoints: %llu\nflush_errors: %llu\n"
        "write_through: %u\nlog_forces: %llu\n",
        files, held, (unsigned long long)cache.pages, (unsigned long long)cache.dirty,
        (unsigned long long)cache.hits, (unsigned long long)cache.loads, (unsigned long long)cache.written,
        (unsigned long long)cache.evicted, (unsigned long long)flushes, (unsigned long long)checkpoints,
        (unsigned long long)flush_errors, through ? 1u : 0u, (unsigned long long)log_forces);
}
