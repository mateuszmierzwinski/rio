/* The XFS volume lock (ROADMAP §3 L1) under real threads, on images
 * `mkfs.xfs` made (`xfs_lock_test.sh`).
 *
 * **The model is the kernel's.** One mutex, `bkl`, is the kernel lock: a
 * thread holds it whenever it is inside the filesystem. The device releases
 * it while it "transfers" — what an interrupt-driven driver does through
 * `irqwait_wait` — and every sleeping lock (the volume lock's sleep port, each
 * cache's lock) waits on a condition variable over it, as `sched_wait_on`
 * releases the kernel lock. Each volume has its own cache and cache lock, as
 * `volumes.c` gives them; a cache's lock is held across its device calls, so
 * on one volume a second operation waits at its first cache access anyway.
 * **Across volumes it does not**, and the core's module-static scratch is
 * shared by all of them: the control below shows a directory read on one
 * volume getting another volume's bytes in the middle of its own.
 *
 *   xfs_lock_check <a.img> <b.img> <c.img>     the scratch and the check
 *   xfs_lock_check --r1 <c.img>                R1 met by a reader
 *
 * a and b: `-n size=8192` with a directory of 300 names each (/d, /e, made by
 * mkfs from a protofile: a directory block is two filesystem blocks, so a read
 * gathers it into the shared scratch); c: mkfs defaults. Exits non-zero
 * on the first failure. Every case says what a wrong lock would do. */
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/rwlock.h"
#include "core/xfs/xfs.h"
#include "core/xfs/xfs_format.h"
#include "core/xfs/xfs_internal.h"

#define BS 4096u
#define SLOTS 64u
#define NAMES 300u     /* enough for a leaf directory of several 8 KiB blocks */
#define HOLD_MS 20     /* one held device read */
#define SETTLE_MS 100  /* long enough for a thread that could get in to do so */
#define NOW 1761609600u

/* ── the kernel lock, the sleeping locks, the device ───────────────────── */

static pthread_mutex_t bkl = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t woken = PTHREAD_COND_INITIALIZER;
static __thread int hold_reads_ms; /* this thread's device reads are held open */

static void sleep_ms(int ms) {
    struct timespec t = {.tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

/* One bounded wait with the kernel lock released (the sleep port). */
static void bkl_wait(void *self, const void *chan) {
    struct timespec until;
    (void)self;
    (void)chan;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 2000000L;
    until.tv_sec += until.tv_nsec / 1000000000L;
    until.tv_nsec %= 1000000000L;
    (void)pthread_cond_timedwait(&woken, &bkl, &until);
}

static void bkl_wake(void *self, const void *chan) {
    (void)self;
    (void)chan;
    pthread_cond_broadcast(&woken);
}

/* The asking thread, for a lock that lets its own exclusive holder through. */
static uint64_t thread_who(void *self) {
    (void)self;
    return (uint64_t)pthread_self();
}

static const struct sleep_port sleeper = {.wait = bkl_wait, .wake_all = bkl_wake,
                                          .who = thread_who};

/* A cache's lock: `irqwait_device` — one holder, a waiter sleeps. */
struct sleeping_mutex {
    bool busy;
};

static void mutex_take(void *self) {
    struct sleeping_mutex *m = self;
    while (m->busy) {
        bkl_wait(NULL, m);
    }
    m->busy = true;
}

static void mutex_give(void *self) {
    ((struct sleeping_mutex *)self)->busy = false;
    pthread_cond_broadcast(&woken);
}

/* One volume: its image, device, cache, cache lock and filesystem. */
struct volume {
    int fd;
    struct blockdev dev;
    struct bcache cache;
    struct sleeping_mutex cache_lock;
    uint8_t mem[SLOTS * BS];
    struct xfs fs;
};

static struct volume vols[3];

/* A device transfer: with the kernel lock let go for HOLD_MS when this
 * thread's reads are held, as an interrupt-driven driver's wait. */
static int img_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    struct volume *v = self;
    ssize_t n = pread(v->fd, buf, (size_t)count * BS, (off_t)(lba * BS));
    if (hold_reads_ms > 0) {
        pthread_mutex_unlock(&bkl);
        sleep_ms(hold_reads_ms);
        pthread_mutex_lock(&bkl);
    }
    return n == (ssize_t)((size_t)count * BS) ? KERR_OK : KERR_IO;
}

static int img_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    struct volume *v = self;
    ssize_t n = pwrite(v->fd, buf, (size_t)count * BS, (off_t)(lba * BS));
    return n == (ssize_t)((size_t)count * BS) ? KERR_OK : KERR_IO;
}

static int img_flush(void *self) {
    return fsync(((struct volume *)self)->fd) == 0 ? KERR_OK : KERR_IO;
}

static void to_stderr(void *self, const char *buf, size_t len) {
    (void)self;
    (void)fwrite(buf, 1, len, stderr);
}

static const struct console_port console = {.write = to_stderr, .self = NULL};

static void fail(const char *what) {
    fprintf(stderr, "xfs_lock_check: FAIL: %s\n", what);
    exit(1);
}

static void must(int rc, const char *what) {
    if (rc != KERR_OK) {
        fprintf(stderr, "xfs_lock_check: %s: rc %d\n", what, rc);
        exit(1);
    }
}

/* Opens and mounts `path` as volume `v`, its cache locked as the kernel's. */
static void open_volume(struct volume *v, const char *path) {
    struct stat st;
    v->fd = open(path, O_RDWR);
    if (v->fd < 0 || fstat(v->fd, &st) != 0) {
        perror(path);
        exit(2);
    }
    v->dev = (struct blockdev){.read = img_read, .write = img_write, .flush = img_flush,
                               .self = v, .block_size = BS, .blocks = (uint64_t)st.st_size / BS};
    must(bcache_init(&v->cache, &v->dev, v->mem, SLOTS), "bcache_init");
    bcache_set_lock(&v->cache, (struct exclusion_port){.take = mutex_take, .give = mutex_give,
                                                       .self = &v->cache_lock});
    must(xfs_mount(&v->fs, &v->cache), "mount");
}

/* ── setting the images up (one thread, no lock) ───────────────────────── */

static uint8_t payload[65536];

/* A file `name` in the root holding `len` bytes of the payload; its inode. */
static uint64_t make_file(struct volume *v, const char *name, uint32_t len) {
    struct xfs_inode root, ip;
    uint64_t ino = 0;
    uint32_t put = 0;
    must(xfs_path_lookup(&v->fs, "/", &root), "the root");
    must(xfs_create(&v->fs, &root, name, (uint32_t)strlen(name), 0100644, NOW, &ino), name);
    must(xfs_inode_read(&v->fs, ino, &ip), name);
    must(xfs_file_write(&v->fs, &ip, 0, payload, len, &put), name);
    must(xfs_flush(&v->fs), "flush");
    return ino;
}

/* ── 1. two volumes, one directory read each, the scratch between them ─── */

struct listing {
    char prefix;
    uint32_t count; /* names with the expected prefix */
    uint32_t wrong; /* anything else but "." and ".." */
};

static int tally(void *self, const struct xfs_dirent *e) {
    struct listing *l = self;
    bool dots = e->name[0] == '.' && (e->name_len == 1u || (e->name_len == 2u && e->name[1] == '.'));
    if (!dots) {
        l->count += e->name[0] == l->prefix ? 1u : 0u;
        l->wrong += e->name[0] == l->prefix ? 0u : 1u;
    }
    return KERR_OK;
}

/* Lists `path` on `v` under its lock (if any); the caller holds `bkl`. */
static bool list_whole(struct volume *v, const char *path, char prefix) {
    struct xfs_inode dir;
    struct listing l = {.prefix = prefix};
    int rc;
    xfs_enter_shared(&v->fs);
    rc = xfs_path_lookup(&v->fs, path, &dir);
    rc = rc != KERR_OK ? rc : xfs_dir_list(&v->fs, &dir, tally, &l);
    xfs_leave(&v->fs);
    return rc == KERR_OK && l.count == NAMES && l.wrong == 0u;
}

static volatile bool a_done;
static uint32_t b_rounds;

/* Volume b's directory, listed again and again until a's read is done. */
static void *list_b_until_a_is_done(void *arg) {
    (void)arg;
    pthread_mutex_lock(&bkl);
    while (!a_done) {
        (void)list_whole(&vols[1], "/e", 'e');
        b_rounds++;
        pthread_mutex_unlock(&bkl);
        sleep_ms(1);
        pthread_mutex_lock(&bkl);
    }
    pthread_mutex_unlock(&bkl);
    return NULL;
}

/* a's directory read from a cold cache, every device read held open, while
 * b's is read in a loop; the locks as given. Whether a's came out whole. */
static bool a_read_whole_beside_b(struct rwlock *la, struct rwlock *lb) {
    pthread_t b;
    bool whole;
    xfs_set_lock(&vols[0].fs, la);
    xfs_set_lock(&vols[1].fs, lb);
    a_done = false;
    b_rounds = 0;
    bcache_invalidate(&vols[0].cache);
    pthread_create(&b, NULL, list_b_until_a_is_done, NULL);
    sleep_ms(5);
    pthread_mutex_lock(&bkl);
    hold_reads_ms = HOLD_MS;
    whole = list_whole(&vols[0], "/d", 'd');
    hold_reads_ms = 0;
    a_done = true;
    pthread_mutex_unlock(&bkl);
    pthread_join(b, NULL);
    return whole;
}

/* Each of a and b remounted with its own scratch (or the module's one). */
static void *own_scratch[2];

static void use_scratch(bool own) {
    for (uint32_t i = 0; i < 2u; i++) {
        xfs_set_scratch(&vols[i].fs, own ? own_scratch[i] : NULL);
        bcache_invalidate(&vols[i].cache);
        must(xfs_mount(&vols[i].fs, &vols[i].cache), "the remount");
    }
}

/* One arrangement: whether a's read must come out whole, and what to say. */
static void expect_arrangement(struct rwlock *la, struct rwlock *lb, bool whole,
                               const char *what) {
    if (a_read_whole_beside_b(la, lb) != whole) {
        fprintf(stderr, "xfs_lock_check: %s: a's directory read came out %s\n", what,
                whole ? "wrong" : "whole");
        fail(what);
    }
    printf("xfs_lock_check: %s: a's directory %s (%u of b's reads beside it)\n", what,
           whole ? "whole" : "CORRUPTED, as the control must be", b_rounds);
}

/* The kernel's arrangement — each volume its own scratch and its own lock —
 * then the controls on the module's one scratch: with a lock per volume and
 * with none, b's reads land in the middle of a's gather; with one lock for
 * both (the previous arrangement) a is whole again. */
static void case_scratch_across_volumes(void) {
    static struct rwlock one, per_a, per_b;
    rwlock_init(&one, sleeper);
    rwlock_init(&per_a, sleeper);
    rwlock_init(&per_b, sleeper);
    use_scratch(true);
    expect_arrangement(&per_a, &per_b, true, "own scratch, a lock per volume");
    use_scratch(false);
    expect_arrangement(&per_a, &per_b, false, "control: one scratch, a lock per volume");
    expect_arrangement(NULL, NULL, false, "control: one scratch, no lock");
    expect_arrangement(&one, &one, true, "one scratch, one lock for both");
    xfs_set_lock(&vols[0].fs, NULL);
    xfs_set_lock(&vols[1].fs, NULL);
}

/* ── 2. a live check beside a reader, a writer and a late reader ───────── */

static struct rwlock vol_c_lock;
static bool gate_open;     /* lets the check past its arena allocation */
static bool check_at_gate; /* the check holds the lock shared, waiting */
static char events[8];     /* who got in, in order: R, W, 2 (the late reader), K out */
static uint32_t nevents;
static int check_rc;
static struct xfs_repair_report check_report;

static void note(char who) {
    events[nevents++] = who;
}

/* The check's arena: it waits at the gate, the lock held shared — a check
 * long enough for everything below to happen inside it. */
static void *gated_alloc(void *self, uint64_t bytes) {
    (void)self;
    check_at_gate = true;
    while (!gate_open) {
        bkl_wait(NULL, &gate_open);
    }
    return calloc(1, bytes);
}

static void arena_free(void *self, void *p) {
    (void)self;
    free(p);
}

static void *run_check(void *arg) {
    struct xfs_boot_mount b = {.mode = XFS_BOOT_REPAIR_CHECK, .now_s = NOW,
                               .arena = {.alloc = gated_alloc, .release = arena_free}};
    (void)arg;
    pthread_mutex_lock(&bkl);
    check_rc = xfs_check_live(&vols[2].fs, &b, "the test volume (live)", &check_report);
    note('K');
    pthread_mutex_unlock(&bkl);
    return NULL;
}

/* A reader: the file read whole; `who` noted once inside. */
static void *read_file(void *arg) {
    struct xfs_inode ip;
    uint32_t got = 0;
    static uint8_t buf[sizeof payload];
    pthread_mutex_lock(&bkl);
    xfs_enter_shared(&vols[2].fs);
    note((char)(long)arg);
    must(xfs_path_lookup(&vols[2].fs, "/f", &ip), "the reader's lookup");
    must(xfs_file_read(&vols[2].fs, &ip, 0, buf, sizeof buf, &got), "the reader's read");
    xfs_leave(&vols[2].fs);
    pthread_mutex_unlock(&bkl);
    return got == sizeof buf && memcmp(buf, payload, got) == 0 ? NULL : (void *)1;
}

static void *write_file(void *arg) {
    (void)arg;
    pthread_mutex_lock(&bkl);
    xfs_enter_exclusive(&vols[2].fs);
    note('W');
    (void)make_file(&vols[2], "w_new", 4096u);
    xfs_leave(&vols[2].fs);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

/* Reads a `bool` the threads write, under the kernel lock. */
static bool now_true(const bool *flag) {
    bool v;
    pthread_mutex_lock(&bkl);
    v = *flag;
    pthread_mutex_unlock(&bkl);
    return v;
}

static void wait_for(const bool *flag) {
    while (!now_true(flag)) {
        sleep_ms(1);
    }
}

/* The check holds the lock shared; a reader comes and goes inside it. */
static void reader_inside_the_check(pthread_t *k) {
    pthread_t r;
    void *bad = NULL;
    pthread_create(k, NULL, run_check, NULL);
    wait_for(&check_at_gate);
    pthread_create(&r, NULL, read_file, (void *)'R');
    pthread_join(r, &bad);
    if (bad != NULL || nevents != 1u || events[0] != 'R') {
        fail("a reader did not read while the check ran");
    }
}

/* A writer arrives and waits; a reader after it waits behind it. */
static void writer_then_reader_wait(pthread_t *w, pthread_t *r2) {
    pthread_create(w, NULL, write_file, NULL);
    sleep_ms(SETTLE_MS);
    pthread_create(r2, NULL, read_file, (void *)'2');
    sleep_ms(SETTLE_MS);
    pthread_mutex_lock(&bkl);
    if (nevents != 1u || vol_c_lock.writers_waiting != 1u) {
        fail("the writer or the late reader got in while the check held the lock");
    }
    gate_open = true;
    pthread_cond_broadcast(&woken);
    pthread_mutex_unlock(&bkl);
}

static void case_check_beside_reader_and_writer(void) {
    pthread_t k, w, r2;
    struct xfs_inode ip;
    rwlock_init(&vol_c_lock, sleeper);
    xfs_set_lock(&vols[2].fs, &vol_c_lock);
    reader_inside_the_check(&k);
    writer_then_reader_wait(&w, &r2);
    pthread_join(k, NULL);
    pthread_join(w, NULL);
    pthread_join(r2, NULL);
    events[nevents] = '\0';
    if (strcmp(events, "RKW2") != 0) {
        fprintf(stderr, "xfs_lock_check: order %s, want RKW2\n", events);
        fail("the check, the writer and the late reader went in the wrong order");
    }
    if (check_rc != KERR_OK || xfs_repair_fixes(&check_report) != 0u ||
        check_report.inodes_checked == 0u) {
        fail("the live check of a sound volume found something, or checked nothing");
    }
    must(xfs_path_lookup(&vols[2].fs, "/w_new", &ip), "the writer's file");
    printf("xfs_lock_check: a reader read inside the check (%llu inodes checked, nothing "
           "found); the writer waited for it, the late reader for the writer\n",
           (unsigned long long)check_report.inodes_checked);
}


/* ── 4. group and inode locks below the volume lock ────────────────────── */

static volatile int inside_group;     /* threads holding a group lock now */
static volatile int most_inside_group;

/* Holds volume c shared and group `agno` exclusive across a held device
 * wait (the kernel lock let go), counting who is inside at once. */
static void *hold_group(void *arg) {
    struct xfs_held h = {.n = 0};
    pthread_mutex_lock(&bkl);
    xfs_enter_shared(&vols[2].fs);
    must(xfs_group_enter(&vols[2].fs, &h, (uint32_t)(long)arg, true), "a group lock");
    inside_group++;
    most_inside_group = inside_group > most_inside_group ? inside_group : most_inside_group;
    pthread_mutex_unlock(&bkl);
    sleep_ms(SETTLE_MS);
    pthread_mutex_lock(&bkl);
    inside_group--;
    xfs_held_leave(&h);
    xfs_leave(&vols[2].fs);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

/* Two writers in groups `a` and `b` at once; how many were ever inside together. */
static int writers_in_groups(uint32_t a, uint32_t b) {
    pthread_t t1, t2;
    most_inside_group = 0;
    pthread_create(&t1, NULL, hold_group, (void *)(long)a);
    pthread_create(&t2, NULL, hold_group, (void *)(long)b);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    return most_inside_group;
}

/* The order, refused rather than taken: a lower group after a higher, a group
 * after an inode, an upgrade, and any of them without the volume lock. */
static void refusals_are_counted(struct xfs *fs) {
    struct xfs_held h = {.n = 0};
    uint64_t before = xfs_lock_order_violations();
    pthread_mutex_lock(&bkl);
    if (xfs_group_enter(fs, &h, 1u, true) != KERR_DEADLK) {
        fail("a group lock without the volume lock was taken");
    }
    xfs_enter_shared(fs);
    must(xfs_group_enter(fs, &h, 3u, false), "group 3");
    must(xfs_group_enter(fs, &h, 3u + XFS_GROUP_STRIPES, false), "its stripe again, shared");
    must(xfs_inode_enter(fs, &h, 128u, true), "an inode after it");
    if (xfs_group_enter(fs, &h, 1u, true) != KERR_DEADLK ||
        xfs_group_enter(fs, &h, 3u, true) != KERR_DEADLK || h.n != 2u) {
        fail("a lock out of order, or an upgrade, was taken");
    }
    xfs_held_leave(&h);
    xfs_leave(fs);
    pthread_mutex_unlock(&bkl);
    if (xfs_lock_order_violations() - before != 3u) {
        fail("the order checker did not count every refusal");
    }
}

static void case_group_and_inode_locks(void) {
    static struct rwlock lock;
    rwlock_init(&lock, sleeper);
    xfs_set_lock(&vols[2].fs, &lock);
    if (writers_in_groups(1u, 2u) != 2) {
        fail("writers in two groups under a shared volume did not run together");
    }
    if (writers_in_groups(2u, 2u) != 1) {
        fail("two writers in one group were inside together");
    }
    refusals_are_counted(&vols[2].fs);
    xfs_set_lock(&vols[2].fs, NULL);
    printf("xfs_lock_check: group locks: two groups together, one group alone; out of order, "
           "upgrade and no volume lock refused and counted (%llu)\n",
           (unsigned long long)xfs_lock_order_violations());
}

/* ── 3. R1 met by a reader: the flag waits for an exclusive hold ───────── */

static bool flagged_on_disk(const struct volume *v) {
    uint8_t be[4];
    if (pread(v->fd, be, sizeof be, XFS_SB_FEAT_INCOMPAT) != (ssize_t)sizeof be) {
        fail("reading the superblock");
    }
    return (((uint32_t)be[0] << 24 | (uint32_t)be[1] << 16 | (uint32_t)be[2] << 8 | be[3]) &
            XFS_FEAT_IN_NEEDSREPAIR) != 0u;
}

/* The victim's inode overwritten on the image itself, the cache dropped. */
static void damage(struct volume *v, uint64_t ino) {
    uint64_t block;
    uint32_t boffset;
    uint8_t junk[256];
    memset(junk, 0xa5, sizeof junk);
    xfs_inode_place(&v->fs, ino, &block, &boffset);
    if (pwrite(v->fd, junk, sizeof junk, (off_t)(block * BS + boffset)) != (ssize_t)sizeof junk) {
        fail("damaging the inode");
    }
}

/* A reader meets the damage under the lock (or none); whether the flag was
 * on the disk before it left, and after. */
static void read_the_damage(struct volume *v, struct rwlock *lock, bool *before, bool *after) {
    struct xfs_inode ip;
    bcache_invalidate(&v->cache);
    must(xfs_mount(&v->fs, &v->cache), "the remount");
    xfs_set_lock(&v->fs, lock);
    pthread_mutex_lock(&bkl);
    xfs_enter_shared(&v->fs);
    if (xfs_path_lookup(&v->fs, "/victim", &ip) != KERR_UCLEAN) {
        fail("the damaged inode did not answer EUCLEAN");
    }
    *before = flagged_on_disk(v);
    xfs_leave(&v->fs);
    *after = flagged_on_disk(v);
    pthread_mutex_unlock(&bkl);
    xfs_set_lock(&v->fs, NULL);
}

static void case_corruption_met_by_a_reader(void) {
    struct volume *v = &vols[2];
    static struct rwlock lock;
    bool before = false, after = false;
    rwlock_init(&lock, sleeper);
    damage(v, make_file(v, "victim", 4096u));
    read_the_damage(v, NULL, &before, &after);
    if (!before) {
        fail("control without a lock: the flag was not written at once");
    }
    must(xfs_needsrepair_set(&v->fs, false), "clearing the flag");
    read_the_damage(v, &lock, &before, &after);
    if (before || !after || v->fs.repair_flag_pending) {
        fail("under a shared hold the flag was not left for the leave, or never written");
    }
    printf("xfs_lock_check: R1 under a shared hold: flag written at the leave, exclusive "
           "(control: at once)\n");
}


/* ── 5. a live repair: reads served, a writer waiting, old-or-new ──────── */

static struct rwlock repair_lock;
static int repair_rc;
static struct xfs_repair_report repair_report;
static volatile bool repair_done;
static uint32_t listings, seen_partial, seen_both, seen_none;

/* A file `name` in directory `dir` holding `len` bytes; its inode. */
static uint64_t make_file_in(struct volume *v, const char *dir, const char *name, uint32_t len) {
    struct xfs_inode d, ip;
    uint64_t ino = 0;
    uint32_t put = 0;
    must(xfs_path_lookup(&v->fs, dir, &d), dir);
    must(xfs_create(&v->fs, &d, name, (uint32_t)strlen(name), 0100644, NOW, &ino), name);
    must(xfs_inode_read(&v->fs, ino, &ip), name);
    must(xfs_file_write(&v->fs, &ip, 0, payload, len, &put), name);
    must(xfs_flush(&v->fs), "flush");
    return ino;
}

/* 300 names between the victims: /d becomes a leaf directory of several
 * blocks, with v1 in the first and v2 in the last, so the repair's two
 * removals touch different blocks and a miss between them is a window. */
static void fill_d(struct volume *v) {
    char name[16];
    for (uint32_t i = 0; i < 300u; i++) {
        struct xfs_inode d;
        snprintf(name, sizeof name, "n%03u-padding", i);
        must(xfs_path_lookup(&v->fs, "/d", &d), "/d");
        must(xfs_create(&v->fs, &d, name, (uint32_t)strlen(name), 0100644, NOW, &(uint64_t){0}),
             name);
    }
    must(xfs_flush(&v->fs), "flush");
}

/* /f, and /d holding `keep` and the two files the damage takes. */
static void make_the_damage(struct volume *v) {
    struct xfs_inode root;
    uint64_t dino = 0, v1, v2;
    (void)make_file(v, "f", sizeof payload);
    must(xfs_path_lookup(&v->fs, "/", &root), "the root");
    must(xfs_mkdir(&v->fs, &root, "d", 1u, NOW, &dino), "/d");
    (void)make_file_in(v, "/d", "keep", 4096u);
    v1 = make_file_in(v, "/d", "v1", 8192u);
    fill_d(v);
    v2 = make_file_in(v, "/d", "v2", 8192u);
    /* Both made before either is damaged: the two share a cluster, and a
     * flush of the second wrote the cache's sound copy over the first. */
    damage(v, v1);
    damage(v, v2);
    bcache_invalidate(&v->cache);
    must(xfs_mount(&v->fs, &v->cache), "the remount");
}

static void *run_repair(void *arg) {
    struct xfs_boot_mount b = {.mode = XFS_BOOT_REPAIR_FORCE, .now_s = NOW,
                               .arena = {.alloc = gated_alloc, .release = arena_free}};
    (void)arg;
    pthread_mutex_lock(&bkl);
    hold_reads_ms = 2; /* the repair's reads take time: the others run inside it */
    repair_rc = xfs_repair_live(&vols[2].fs, &b, "the test volume (live)", &repair_report);
    repair_done = true;
    note('K');
    pthread_mutex_unlock(&bkl);
    return NULL;
}

static int count_victims(void *self, const struct xfs_dirent *e) {
    uint32_t *n = self;
    *n += e->name_len == 2u && e->name[0] == 'v' ? 1u : 0u;
    return KERR_OK;
}

/* Lists /d until the repair is done, tallying how many damaged names each
 * listing saw: both (before), none (after), or one — a repair seen half-way. */
static void *list_d(void *arg) {
    (void)arg;
    pthread_mutex_lock(&bkl);
    while (!repair_done || listings == 0u) {
        struct xfs_inode d;
        uint32_t n = 0;
        /* The cache's clean copies dropped: read pressure, so the repair's next
         * read waits for the device, where an unlocked change is half-way. */
        bcache_invalidate(&vols[2].cache);
        xfs_enter_shared(&vols[2].fs);
        if (xfs_path_lookup(&vols[2].fs, "/d", &d) == KERR_OK &&
            xfs_dir_list(&vols[2].fs, &d, count_victims, &n) == KERR_OK) {
            listings++;
            seen_both += n == 2u ? 1u : 0u;
            seen_none += n == 0u ? 1u : 0u;
            seen_partial += n == 1u ? 1u : 0u;
        }
        xfs_leave(&vols[2].fs);
        pthread_mutex_unlock(&bkl);
        sleep_ms(1);
        pthread_mutex_lock(&bkl);
    }
    pthread_mutex_unlock(&bkl);
    return NULL;
}

static void *write_after(void *arg) {
    (void)arg;
    pthread_mutex_lock(&bkl);
    xfs_enter_exclusive(&vols[2].fs);
    note('W');
    (void)make_file(&vols[2], "w_after", 4096u);
    xfs_leave(&vols[2].fs);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

/* The repair at its gate (volume shared): a reader of /f reads, the lister
 * starts; the gate opens and a writer arrives, which must wait. */
static void during_the_repair(pthread_t *k, pthread_t *l, pthread_t *w) {
    pthread_t r;
    void *bad = NULL;
    pthread_create(k, NULL, run_repair, NULL);
    wait_for(&check_at_gate);
    pthread_create(&r, NULL, read_file, (void *)'R');
    pthread_join(r, &bad);
    if (bad != NULL || nevents != 1u) {
        fail("a reader of an unaffected file did not read during the repair");
    }
    pthread_create(l, NULL, list_d, NULL);
    sleep_ms(20);
    pthread_mutex_lock(&bkl);
    gate_open = true;
    pthread_cond_broadcast(&woken);
    pthread_mutex_unlock(&bkl);
    sleep_ms(5);
    pthread_create(w, NULL, write_after, NULL);
}

static void judge_the_repair(void) {
    struct xfs_repair_report again;
    struct xfs_boot_mount b = {.mode = XFS_BOOT_REPAIR_CHECK, .now_s = NOW,
                               .arena = {.alloc = gated_alloc, .release = arena_free}};
    struct xfs_inode ip;
    events[nevents] = '\0';
    if (strcmp(events, "RKW") != 0 || repair_rc != KERR_OK || repair_report.inodes_bad != 2u ||
        repair_report.entries_removed != 2u) {
        fprintf(stderr, "xfs_lock_check: order %s, rc %d, %u bad, %u entries removed\n", events,
                repair_rc, repair_report.inodes_bad, repair_report.entries_removed);
        fail("the live repair, the reader and the writer went wrong");
    }
    if (seen_partial != 0u || seen_both == 0u || seen_none == 0u) {
        fprintf(stderr, "xfs_lock_check: %u listings: %u both, %u none, %u half-way\n", listings,
                seen_both, seen_none, seen_partial);
        fail("a reader of the repaired directory saw it half-way, or not both sides");
    }
    pthread_mutex_lock(&bkl);
    if (xfs_check_live(&vols[2].fs, &b, "after", &again) != KERR_OK ||
        xfs_path_lookup(&vols[2].fs, "/w_after", &ip) != KERR_OK ||
        xfs_path_lookup(&vols[2].fs, "/d/keep", &ip) != KERR_OK) {
        fail("after the live repair: the check found more, or a file is missing");
    }
    pthread_mutex_unlock(&bkl);
}

static void case_live_repair(void) {
    pthread_t k, l, w;
    make_the_damage(&vols[2]);
    rwlock_init(&repair_lock, sleeper);
    xfs_set_lock(&vols[2].fs, &repair_lock);
    nevents = 0;
    gate_open = check_at_gate = false;
    during_the_repair(&k, &l, &w);
    pthread_join(k, NULL);
    pthread_join(l, NULL);
    pthread_join(w, NULL);
    judge_the_repair();
    must(xfs_flush(&vols[2].fs), "the last flush");
    printf("xfs_lock_check: live repair: %u bad inodes, %u entries removed; a reader read inside "
           "it, a writer waited for it; /d listed %u times (%u before, %u after, 0 half-way)\n",
           repair_report.inodes_bad, repair_report.entries_removed, listings, seen_both,
           seen_none);
}

/* a, b and c mounted; a and b each given a scratch of their own for case 1;
 * c given the file the readers read. */
static void open_the_three(char **argv) {
    for (uint32_t i = 0; i < 3u; i++) {
        open_volume(&vols[i], argv[i + 1]);
    }
    for (uint32_t i = 0; i < 2u; i++) {
        own_scratch[i] = calloc(1, xfs_scratch_bytes());
    }
    (void)make_file(&vols[2], "f", sizeof payload);
}

/* The one-image runs: `--r1` and `--repair`; false for anything else. */
static bool one_image_run(const char *what, const char *image) {
    bool r1 = strcmp(what, "--r1") == 0, repair = strcmp(what, "--repair") == 0;
    if (!r1 && !repair) {
        return false;
    }
    open_volume(&vols[2], image);
    if (r1) {
        case_corruption_met_by_a_reader();
    } else {
        case_live_repair();
    }
    return true;
}

int main(int argc, char **argv) {
    if (argc != 4 && argc != 3) {
        fprintf(stderr, "usage: %s <a.img> <b.img> <c.img> | --r1 <c.img> | --repair <d.img>\n",
                argv[0]);
        return 2;
    }
    console_attach(&console);
    for (uint32_t i = 0; i < sizeof payload; i++) {
        payload[i] = (uint8_t)(i * 31u + 7u);
    }
    if (argc == 3) {
        return one_image_run(argv[1], argv[2]) ? 0 : 2;
    }
    open_the_three(argv);
    case_scratch_across_volumes();
    case_check_beside_reader_and_writer();
    case_group_and_inode_locks();
    for (uint32_t i = 0; i < 3u; i++) {
        must(xfs_flush(&vols[i].fs), "the last flush");
    }
    printf("xfs_lock_check: every case passed\n");
    return 0;
}
